//! In-game resource pages (always on): the pages are drawn by vimp.asi inside the game's
//! window instead of in a window of this program over it, so the game never loses the foreground (no hitch when a
//! page takes or gives back the keyboard) and every key reaches the page from the game's own message queue.
//!
//! WebView2 has no off-screen rendering (no CEF-style `OnPaint`). What it has is the window it draws in, and
//! Windows.Graphics.Capture (WGC) can read a window's picture as a D3D11 texture whether it is on screen or not.
//! So `vimp nui --surface` keeps its WebView2 window where nobody sees it (off every monitor) and never active,
//! and this module:
//!
//! - captures that window with WGC, copies each new picture to a staging texture and from there into a shared
//!   memory section of three slots (a lock-free triple buffer: the game always reads a whole picture, never one
//!   being written), with the rectangle that changed since the picture the game last took;
//! - reads the game's input (keys, characters, mouse) from a second shared section, a ring vimp.asi fills from the
//!   game window's message queue, and gives it to the page with the DevTools protocol (`Input.dispatchKeyEvent`,
//!   `Input.dispatchMouseEvent`), which needs neither focus nor the foreground.
//!
//! Both sections are named, made here, and announced to vimp.asi with a `FROM_SURFACE` frame on the socket
//! (client/nui.cpp). client/nui_surface.h reads the same layouts; keep both in step.

use std::sync::atomic::{AtomicU32, Ordering};

// ---- the picture: layout ------------------------------------------------------------------------------------
//
// Section `Local\vimp-nui-surface-<helper pid>-<generation>`, one per size (a new size is a new section):
//
//   0   u32 magic "VNUI"            16  u32 stride (bytes per row, width * 4)
//   4   u32 version (1)             20  u32 middle: the slot between writer and reader (bits 0-1) | FRESH (bit 2)
//   8   u32 width                   24  u32 pictures published (for the log)
//   12  u32 height                  32  3 x { i32 left, top, right, bottom }: what changed, per slot
//   80  3 x { u32 publication seq, u32 QPC low, u32 QPC high }: optional diagnostics (zero in old helpers).
//   4096 + i * stride * height: slot i, top-down BGRA, premultiplied alpha (as WGC gives it and as
//        UpdateLayeredWindow and a D3D blend with ONE / INV_SRC_ALPHA both want it).

pub const SURFACE_MAGIC: u32 = 0x4955_4E56; // "VNUI"
pub const SURFACE_VERSION: u32 = 1;
pub const HEADER_BYTES: usize = 4096;
pub const SLOTS: u32 = 3;
pub const FRESH: u32 = 4;
pub const OFF_MAGIC: usize = 0;
pub const OFF_VERSION: usize = 4;
pub const OFF_WIDTH: usize = 8;
pub const OFF_HEIGHT: usize = 12;
pub const OFF_STRIDE: usize = 16;
pub const OFF_MIDDLE: usize = 20;
pub const OFF_PUBLISHED: usize = 24;
pub const OFF_DIRTY: usize = 32;
pub const OFF_FRAME_META: usize = 80;
pub const FRAME_META_BYTES: usize = 12;

/// Bytes a section for a `width` x `height` picture takes.
pub fn surface_bytes(width: u32, height: u32) -> usize {
    HEADER_BYTES + SLOTS as usize * width as usize * 4 * height as usize
}

/// A rectangle in pixels, right and bottom excluded. Empty when `right <= left` or `bottom <= top`.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct DirtyRect {
    pub left: i32,
    pub top: i32,
    pub right: i32,
    pub bottom: i32,
}

impl DirtyRect {
    pub fn full(width: u32, height: u32) -> Self {
        Self { left: 0, top: 0, right: width as i32, bottom: height as i32 }
    }
    pub fn is_empty(&self) -> bool {
        self.right <= self.left || self.bottom <= self.top
    }
    pub fn union(self, o: DirtyRect) -> DirtyRect {
        if self.is_empty() {
            return o;
        }
        if o.is_empty() {
            return self;
        }
        DirtyRect {
            left: self.left.min(o.left),
            top: self.top.min(o.top),
            right: self.right.max(o.right),
            bottom: self.bottom.max(o.bottom),
        }
    }
}

/// The part of `cur` that is not `prev` (both `height` rows of `stride` bytes, 4 bytes a pixel), as one
/// rectangle; empty when the two are the same. Rows are compared whole first, so an unchanged page costs one
/// `memcmp` of the picture.
pub fn diff_rect(prev: &[u8], cur: &[u8], width: u32, height: u32, stride: usize) -> DirtyRect {
    let (w, h) = (width as usize, height as usize);
    fn row_of(buf: &[u8], y: usize, stride: usize, w: usize) -> &[u8] {
        &buf[y * stride..y * stride + w * 4]
    }
    let row = |buf, y| row_of(buf, y, stride, w);
    let Some(top) = (0..h).find(|&y| row(prev, y) != row(cur, y)) else {
        return DirtyRect::default();
    };
    let bottom = (top..h).rev().find(|&y| row(prev, y) != row(cur, y)).unwrap_or(top) + 1;
    let (mut left, mut right) = (w, 0usize);
    for y in top..bottom {
        let (a, b) = (row(prev, y), row(cur, y));
        if a == b {
            continue;
        }
        if let Some(l) = (0..left).find(|&x| a[x * 4..x * 4 + 4] != b[x * 4..x * 4 + 4]) {
            left = l;
        }
        if let Some(r) = (right..w).rev().find(|&x| a[x * 4..x * 4 + 4] != b[x * 4..x * 4 + 4]) {
            right = r + 1;
        }
    }
    DirtyRect { left: left as i32, top: top as i32, right: right as i32, bottom: bottom as i32 }
}

/// The writer's side of the triple buffer. Three slots: the writer owns `back`, the reader owns its own (it
/// keeps it until it swaps), and the third is `middle`, in shared memory. Publishing swaps `back` with `middle`
/// and marks it FRESH; the reader swaps its slot with `middle` only when FRESH is set. Neither ever waits.
///
/// Each published slot carries the rectangle that changed since the picture the reader holds. When the reader
/// did not take the previous picture (FRESH was still set at the swap), that picture's rectangle is added to the
/// next one's, so the reader never misses a change.
#[derive(Debug)]
pub struct Publisher {
    pub back: u32,
    /// The rectangle of the last picture published (what it changed since the reader's picture then).
    carried: DirtyRect,
}

impl Default for Publisher {
    fn default() -> Self {
        Self::new()
    }
}

impl Publisher {
    /// Fresh section: slot 0 is the writer's, 1 is `middle` (the header must say 1, not FRESH), 2 the reader's.
    pub const INITIAL_MIDDLE: u32 = 1;
    pub fn new() -> Self {
        Self { back: 0, carried: DirtyRect::default() }
    }

    /// The picture in `back` is written and `changed` is what differs from the previous picture. Writes the
    /// slot's rectangle with `set_dirty(slot, rect)` and then makes it the newest. Returns the rectangle written.
    pub fn publish(&mut self, middle: &AtomicU32, changed: DirtyRect, set_dirty: impl FnOnce(u32, DirtyRect)) -> DirtyRect {
        // The last picture not taken yet: the reader still holds an older one, so this one must also say what
        // the last one changed. If the reader takes it between this look and the swap, the rectangle is only
        // bigger than needed (only this side ever sets FRESH, so "taken" cannot turn back).
        let pending = middle.load(Ordering::Acquire) & FRESH != 0;
        let rect = if pending { self.carried.union(changed) } else { changed };
        set_dirty(self.back, rect);
        let prev = middle.swap(self.back | FRESH, Ordering::AcqRel);
        self.carried = rect;
        self.back = prev & 3;
        rect
    }
}

/// The reader's side (vimp.asi does the same in client/nui_surface.h; here for the tests).
#[cfg(test)]
#[derive(Debug)]
pub struct Taker {
    pub front: u32,
}

#[cfg(test)]
impl Default for Taker {
    fn default() -> Self {
        Self::new()
    }
}

#[cfg(test)]
impl Taker {
    pub fn new() -> Self {
        Self { front: 2 }
    }
    /// Takes the newest picture if there is one: its slot.
    pub fn take(&mut self, middle: &AtomicU32) -> Option<u32> {
        if middle.load(Ordering::Acquire) & FRESH == 0 {
            return None;
        }
        self.front = middle.swap(self.front, Ordering::AcqRel) & 3;
        Some(self.front)
    }
}

// ---- the input: layout --------------------------------------------------------------------------------------
//
// Section `Local\vimp-nui-input-<helper pid>`, filled by vimp.asi (one writer: the game window's thread):
//
//   0 u32 magic "VNIN"   4 u32 version (1)   8 u32 capacity (events, a power of two)   12 u32 event size (16)
//   64 u32 head: events written (wraps)      128 u32 tail: events read (wraps)          132 u32 dropped (ring full)
//   256: the events, 16 bytes each: u8 kind, u8 flags, u16 mods, u32 a, i32 x, i32 y

pub const INPUT_MAGIC: u32 = 0x4E49_4E56; // "VNIN"
pub const INPUT_VERSION: u32 = 1;
pub const INPUT_CAPACITY: u32 = 4096;
pub const INPUT_EVENT_BYTES: usize = 16;
pub const IN_OFF_HEAD: usize = 64;
pub const IN_OFF_TAIL: usize = 128;
#[allow(dead_code)] // written by vimp.asi; part of the layout
pub const IN_OFF_DROPPED: usize = 132;
pub const IN_OFF_EVENTS: usize = 256;

pub fn input_bytes() -> usize {
    IN_OFF_EVENTS + INPUT_CAPACITY as usize * INPUT_EVENT_BYTES
}

// Kinds.
pub const EV_KEY_DOWN: u8 = 1; // a = vk | scan << 8 | extended << 16 | repeat << 17; x = the key's character (UTF-16) or 0
pub const EV_KEY_UP: u8 = 2; // as EV_KEY_DOWN
pub const EV_CHAR: u8 = 3; // a = one UTF-16 unit (WM_CHAR)
pub const EV_MOVE: u8 = 4; // x, y: client pixels
pub const EV_BUTTON_DOWN: u8 = 5; // a = button (0 left, 1 right, 2 middle, 3 back, 4 forward); x, y
pub const EV_BUTTON_UP: u8 = 6;
pub const EV_WHEEL: u8 = 7; // a = delta (i32, WHEEL_DELTA 120 a notch, + away from the player); flags bit 0: horizontal

// mods: bits 0-3 as the DevTools protocol's `modifiers` (Alt 1, Ctrl 2, Meta 4, Shift 8); bits 8-12 the mouse
// buttons held, as its `buttons` (left 1, right 2, middle 4, back 8, forward 16).
#[allow(dead_code)]
pub const MOD_ALT: u16 = 1;
#[allow(dead_code)]
pub const MOD_CTRL: u16 = 2;
#[allow(dead_code)]
pub const MOD_META: u16 = 4;
#[allow(dead_code)]
pub const MOD_SHIFT: u16 = 8;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct InputEvent {
    pub kind: u8,
    pub flags: u8,
    pub mods: u16,
    pub a: u32,
    pub x: i32,
    pub y: i32,
}

impl InputEvent {
    pub fn decode(b: &[u8]) -> InputEvent {
        let u32_at = |i: usize| u32::from_le_bytes([b[i], b[i + 1], b[i + 2], b[i + 3]]);
        InputEvent {
            kind: b[0],
            flags: b[1],
            mods: u16::from_le_bytes([b[2], b[3]]),
            a: u32_at(4),
            x: u32_at(8) as i32,
            y: u32_at(12) as i32,
        }
    }
    #[cfg(test)]
    pub fn encode(&self) -> [u8; 16] {
        let mut o = [0u8; 16];
        o[0] = self.kind;
        o[1] = self.flags;
        o[2..4].copy_from_slice(&self.mods.to_le_bytes());
        o[4..8].copy_from_slice(&self.a.to_le_bytes());
        o[8..12].copy_from_slice(&self.x.to_le_bytes());
        o[12..16].copy_from_slice(&self.y.to_le_bytes());
        o
    }
}

/// Reads the events between `tail` and `head` out of a ring of `capacity` events (a power of two) laid out from
/// `events`, and returns the new tail. A head more than `capacity` ahead (a broken writer) skips to the newest.
pub fn drain_ring(events: &[u8], capacity: u32, head: u32, mut tail: u32, out: &mut Vec<InputEvent>) -> u32 {
    if head.wrapping_sub(tail) > capacity {
        tail = head.wrapping_sub(capacity);
    }
    while tail != head {
        let i = (tail & (capacity - 1)) as usize * INPUT_EVENT_BYTES;
        out.push(InputEvent::decode(&events[i..i + INPUT_EVENT_BYTES]));
        tail = tail.wrapping_add(1);
    }
    tail
}

// ---- the input: to the DevTools protocol --------------------------------------------------------------------

/// `KeyboardEvent.key` for keys that make no character (and the space).
fn key_name(vk: u32) -> Option<&'static str> {
    Some(match vk {
        0x08 => "Backspace",
        0x09 => "Tab",
        0x0C => "Clear",
        0x0D => "Enter",
        0x10 | 0xA0 | 0xA1 => "Shift",
        0x11 | 0xA2 | 0xA3 => "Control",
        0x12 | 0xA4 | 0xA5 => "Alt",
        0x13 => "Pause",
        0x14 => "CapsLock",
        0x1B => "Escape",
        0x20 => " ",
        0x21 => "PageUp",
        0x22 => "PageDown",
        0x23 => "End",
        0x24 => "Home",
        0x25 => "ArrowLeft",
        0x26 => "ArrowUp",
        0x27 => "ArrowRight",
        0x28 => "ArrowDown",
        0x2C => "PrintScreen",
        0x2D => "Insert",
        0x2E => "Delete",
        0x5B | 0x5C => "Meta",
        0x5D => "ContextMenu",
        0x70..=0x87 => return Some(F_KEYS[(vk - 0x70) as usize]),
        0x90 => "NumLock",
        0x91 => "ScrollLock",
        _ => return None,
    })
}

const F_KEYS: [&str; 24] = [
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12", "F13", "F14", "F15", "F16", "F17",
    "F18", "F19", "F20", "F21", "F22", "F23", "F24",
];

/// `KeyboardEvent.code` (the physical key) from a set-1 scan code and the extended bit, as Windows reports them.
pub fn key_code(scan: u32, extended: bool) -> &'static str {
    if extended {
        return match scan {
            0x1C => "NumpadEnter",
            0x1D => "ControlRight",
            0x35 => "NumpadDivide",
            0x37 => "PrintScreen",
            0x38 => "AltRight",
            0x45 => "NumLock",
            0x47 => "Home",
            0x48 => "ArrowUp",
            0x49 => "PageUp",
            0x4B => "ArrowLeft",
            0x4D => "ArrowRight",
            0x4F => "End",
            0x50 => "ArrowDown",
            0x51 => "PageDown",
            0x52 => "Insert",
            0x53 => "Delete",
            0x5B => "MetaLeft",
            0x5C => "MetaRight",
            0x5D => "ContextMenu",
            _ => "",
        };
    }
    const MAIN: [&str; 0x59] = [
        "", "Escape", "Digit1", "Digit2", "Digit3", "Digit4", "Digit5", "Digit6", "Digit7", "Digit8", "Digit9",
        "Digit0", "Minus", "Equal", "Backspace", "Tab", "KeyQ", "KeyW", "KeyE", "KeyR", "KeyT", "KeyY", "KeyU",
        "KeyI", "KeyO", "KeyP", "BracketLeft", "BracketRight", "Enter", "ControlLeft", "KeyA", "KeyS", "KeyD",
        "KeyF", "KeyG", "KeyH", "KeyJ", "KeyK", "KeyL", "Semicolon", "Quote", "Backquote", "ShiftLeft",
        "Backslash", "KeyZ", "KeyX", "KeyC", "KeyV", "KeyB", "KeyN", "KeyM", "Comma", "Period", "Slash",
        "ShiftRight", "NumpadMultiply", "AltLeft", "Space", "CapsLock", "F1", "F2", "F3", "F4", "F5", "F6", "F7",
        "F8", "F9", "F10", "Pause", "ScrollLock", "Numpad7", "Numpad8", "Numpad9", "NumpadSubtract", "Numpad4",
        "Numpad5", "Numpad6", "NumpadAdd", "Numpad1", "Numpad2", "Numpad3", "Numpad0", "NumpadDecimal", "", "",
        "IntlBackslash", "F11", "F12",
    ];
    MAIN.get(scan as usize).copied().unwrap_or("")
}

/// A JSON string.
fn json_str(s: &str) -> String {
    let mut o = String::with_capacity(s.len() + 2);
    o.push('"');
    for c in s.chars() {
        match c {
            '"' => o.push_str("\\\""),
            '\\' => o.push_str("\\\\"),
            c if (c as u32) < 0x20 => o.push_str(&format!("\\u{:04x}", c as u32)),
            c => o.push(c),
        }
    }
    o.push('"');
    o
}

/// A DevTools protocol call: the method and its parameters as JSON.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Call {
    pub method: &'static str,
    pub params: String,
}

/// The multiple clicks: a press of the same button within the double-click time and a few pixels of the last one
/// counts one more (a double click is two presses, the second with clickCount 2).
#[derive(Debug, Default)]
pub struct Clicks {
    last: Option<(u32, i32, i32, u64)>,
    count: u32,
}

impl Clicks {
    pub fn press(&mut self, button: u32, x: i32, y: i32, now_ms: u64, double_ms: u64, slop: i32) -> u32 {
        self.count = match self.last {
            Some((b, lx, ly, t))
                if b == button && now_ms.saturating_sub(t) <= double_ms && (x - lx).abs() <= slop && (y - ly).abs() <= slop =>
            {
                self.count + 1
            }
            _ => 1,
        };
        self.last = Some((button, x, y, now_ms));
        self.count
    }
    pub fn count(&self) -> u32 {
        self.count.max(1)
    }
}

/// Turns vimp.asi's input events into DevTools protocol calls: mouse moves in a row become the last one, a high
/// surrogate waits for its low half, and pixels become CSS pixels (`scale`: the page's device pixel ratio).
#[derive(Debug, Default)]
pub struct Translator {
    pub clicks: Clicks,
    high: Option<u16>,
    pub double_ms: u64,
}

const BUTTONS: [&str; 5] = ["left", "right", "middle", "back", "forward"];

impl Translator {
    pub fn new(double_ms: u64) -> Self {
        Self { double_ms, ..Default::default() }
    }

    pub fn translate(&mut self, events: &[InputEvent], scale: f64, now_ms: u64) -> Vec<Call> {
        let mut out = Vec::with_capacity(events.len());
        let scale = if scale > 0.0 { scale } else { 1.0 };
        let css = |v: i32| (v as f64 / scale * 100.0).round() / 100.0;
        for (i, e) in events.iter().enumerate() {
            let mods = e.mods & 0x0F;
            let buttons = (e.mods >> 8) & 0x1F;
            match e.kind {
                EV_KEY_DOWN | EV_KEY_UP => {
                    let vk = e.a & 0xFF;
                    let scan = (e.a >> 8) & 0xFF;
                    let extended = (e.a >> 16) & 1 != 0;
                    let repeat = (e.a >> 17) & 1 != 0;
                    let code = key_code(scan, extended);
                    let ch = char::from_u32(e.x as u32).filter(|c| !c.is_control());
                    let key: String = match (key_name(vk), ch) {
                        (Some(k), _) => k.to_string(),
                        (None, Some(c)) => c.to_string(),
                        (None, None) => "Unidentified".to_string(),
                    };
                    let location = match code {
                        "ShiftLeft" | "ControlLeft" | "AltLeft" | "MetaLeft" => 1,
                        "ShiftRight" | "ControlRight" | "AltRight" | "MetaRight" => 2,
                        c if c.starts_with("Numpad") => 3,
                        _ => 0,
                    };
                    let kind = if e.kind == EV_KEY_DOWN { "rawKeyDown" } else { "keyUp" };
                    out.push(Call {
                        method: "Input.dispatchKeyEvent",
                        params: format!(
                            r#"{{"type":"{kind}","modifiers":{mods},"windowsVirtualKeyCode":{vk},"nativeVirtualKeyCode":{vk},"key":{},"code":{},"autoRepeat":{repeat},"isKeypad":{},"location":{location}}}"#,
                            json_str(&key),
                            json_str(code),
                            location == 3
                        ),
                    });
                }
                EV_CHAR => {
                    let unit = (e.a & 0xFFFF) as u16;
                    let text = if (0xD800..0xDC00).contains(&unit) {
                        self.high = Some(unit);
                        continue;
                    } else if (0xDC00..0xE000).contains(&unit) {
                        match self.high.take() {
                            Some(h) => String::from_utf16_lossy(&[h, unit]),
                            None => continue,
                        }
                    } else {
                        self.high = None;
                        // Control characters are the keys' business (Backspace, Escape, Ctrl+letters), except
                        // Enter's carriage return, which is how a page sees `keypress` for Enter.
                        if unit < 0x20 && unit != 0x0D || unit == 0x7F {
                            continue;
                        }
                        String::from_utf16_lossy(&[unit])
                    };
                    out.push(Call {
                        method: "Input.dispatchKeyEvent",
                        params: format!(
                            r#"{{"type":"char","modifiers":{mods},"text":{t},"unmodifiedText":{t},"key":{t}}}"#,
                            t = json_str(&text)
                        ),
                    });
                }
                EV_MOVE => {
                    // Only the last of a run of moves matters.
                    if events.get(i + 1).is_some_and(|n| n.kind == EV_MOVE) {
                        continue;
                    }
                    out.push(Call {
                        method: "Input.dispatchMouseEvent",
                        params: format!(
                            r#"{{"type":"mouseMoved","x":{},"y":{},"modifiers":{mods},"buttons":{buttons},"button":"none"}}"#,
                            css(e.x),
                            css(e.y)
                        ),
                    });
                }
                EV_BUTTON_DOWN | EV_BUTTON_UP => {
                    let Some(button) = BUTTONS.get(e.a as usize) else { continue };
                    let count = if e.kind == EV_BUTTON_DOWN {
                        self.clicks.press(e.a, e.x, e.y, now_ms, self.double_ms, 4)
                    } else {
                        self.clicks.count()
                    };
                    let kind = if e.kind == EV_BUTTON_DOWN { "mousePressed" } else { "mouseReleased" };
                    out.push(Call {
                        method: "Input.dispatchMouseEvent",
                        params: format!(
                            r#"{{"type":"{kind}","x":{},"y":{},"modifiers":{mods},"buttons":{buttons},"button":"{button}","clickCount":{count}}}"#,
                            css(e.x),
                            css(e.y)
                        ),
                    });
                }
                EV_WHEEL => {
                    // 120 a notch; Chromium scrolls 100 CSS pixels a notch. Away from the player scrolls up.
                    let notches = e.a as i32 as f64 / 120.0;
                    let (dx, dy) = if e.flags & 1 != 0 { (notches * 100.0, 0.0) } else { (0.0, -notches * 100.0) };
                    out.push(Call {
                        method: "Input.dispatchMouseEvent",
                        params: format!(
                            r#"{{"type":"mouseWheel","x":{},"y":{},"modifiers":{mods},"buttons":{buttons},"button":"none","deltaX":{dx},"deltaY":{dy}}}"#,
                            css(e.x),
                            css(e.y)
                        ),
                    });
                }
                _ => {}
            }
        }
        out
    }
}

// ---- Windows: the sections, the capture, the ring -----------------------------------------------------------

pub use platform::*;

mod platform {
    use super::*;
    use std::ffi::c_void;
    use std::sync::{Arc, Mutex};

    use windows::core::{Interface, HSTRING};
    use windows::Graphics::Capture::{Direct3D11CaptureFramePool, GraphicsCaptureItem, GraphicsCaptureSession};
    use windows::Graphics::DirectX::Direct3D11::IDirect3DDevice;
    use windows::Graphics::DirectX::DirectXPixelFormat;
    use windows::Graphics::SizeInt32;
    use windows::Win32::Foundation::{CloseHandle, HANDLE, HMODULE, HWND, INVALID_HANDLE_VALUE};
    use windows::Win32::Graphics::Direct3D::D3D_DRIVER_TYPE_HARDWARE;
    use windows::Win32::Graphics::Direct3D11::{
        D3D11CreateDevice, ID3D11Device, ID3D11DeviceContext, ID3D11Texture2D, D3D11_BIND_FLAG, D3D11_CPU_ACCESS_READ,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, D3D11_MAPPED_SUBRESOURCE, D3D11_MAP_READ, D3D11_RESOURCE_MISC_FLAG,
        D3D11_SDK_VERSION, D3D11_TEXTURE2D_DESC, D3D11_USAGE_STAGING,
    };
    use windows::Win32::Graphics::Dxgi::Common::{DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_SAMPLE_DESC};
    use windows::Win32::Graphics::Dxgi::IDXGIDevice;
    use windows::Win32::System::Memory::{
        CreateFileMappingW, MapViewOfFile, UnmapViewOfFile, FILE_MAP_ALL_ACCESS, MEMORY_MAPPED_VIEW_ADDRESS,
        PAGE_READWRITE,
    };
    use windows::Win32::System::Performance::QueryPerformanceCounter;
    use windows::Win32::System::Threading::{CreateEventW, SetEvent, WaitForSingleObject};
    use windows::Win32::System::WinRT::Direct3D11::{CreateDirect3D11DeviceFromDXGIDevice, IDirect3DDxgiInterfaceAccess};
    use windows::Win32::System::WinRT::Graphics::Capture::IGraphicsCaptureItemInterop;

    /// The least time between two pictures, in 100 ns: 4 ms, so the capture never holds the page back (the page
    /// draws at its screen's rate at most).
    const MIN_PICTURE_INTERVAL_100NS: i64 = 40_000;

    /// A named section of the paging file, mapped whole.
    pub struct Shm {
        handle: HANDLE,
        view: *mut u8,
        pub len: usize,
    }
    unsafe impl Send for Shm {}

    impl Shm {
        pub fn create(name: &str, len: usize) -> Result<Shm, String> {
            Self::mapping(name, len, false)
        }
        pub fn create_new(name: &str, len: usize) -> Result<Shm, String> {
            Self::mapping(name, len, true)
        }
        fn mapping(name: &str, len: usize, exclusive: bool) -> Result<Shm, String> {
            use windows::Win32::Foundation::{GetLastError, ERROR_ALREADY_EXISTS};
            unsafe {
                let wide = HSTRING::from(name);
                let h = CreateFileMappingW(
                    INVALID_HANDLE_VALUE,
                    None,
                    PAGE_READWRITE,
                    (len as u64 >> 32) as u32,
                    len as u32,
                    &wide,
                )
                .map_err(|e| format!("cannot make {name}: {e}"))?;
                if exclusive && GetLastError() == ERROR_ALREADY_EXISTS {
                    let _ = CloseHandle(h);
                    return Err(format!("{name} already exists"));
                }
                let view = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, len);
                if view.Value.is_null() {
                    let _ = CloseHandle(h);
                    return Err(format!("cannot map {name}"));
                }
                Ok(Shm { handle: h, view: view.Value as *mut u8, len })
            }
        }
        pub fn bytes(&self) -> &[u8] {
            unsafe { std::slice::from_raw_parts(self.view, self.len) }
        }
        // The game view's control words can change while its pixel payload is locked for reading.
        pub fn payload(&self, start: usize, len: usize) -> &[u8] {
            assert!(start <= self.len && len <= self.len - start);
            unsafe { std::slice::from_raw_parts(self.view.add(start), len) }
        }
        pub fn bytes_mut(&mut self) -> &mut [u8] {
            unsafe { std::slice::from_raw_parts_mut(self.view, self.len) }
        }
        pub fn u32_at(&self, off: usize) -> &AtomicU32 {
            assert!(off.is_multiple_of(4) && off + 4 <= self.len);
            unsafe { &*(self.view.add(off) as *const AtomicU32) }
        }
    }

    impl Drop for Shm {
        fn drop(&mut self) {
            unsafe {
                let _ = UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: self.view as *mut c_void });
                let _ = CloseHandle(self.handle);
            }
        }
    }

    /// A named auto-reset event.
    pub struct Event {
        pub handle: HANDLE,
    }
    unsafe impl Send for Event {}
    unsafe impl Sync for Event {}
    impl Event {
        pub fn create(name: &str) -> Result<Event, String> {
            let handle = unsafe { CreateEventW(None, false, false, &HSTRING::from(name)) }
                .map_err(|e| format!("cannot make the event {name}: {e}"))?;
            Ok(Event { handle })
        }
        pub fn set(&self) {
            let _ = unsafe { SetEvent(self.handle) };
        }
        /// True when it was set, false after `ms` without.
        pub fn wait(&self, ms: u32) -> bool {
            unsafe { WaitForSingleObject(self.handle, ms) }.0 == 0
        }
    }
    impl Drop for Event {
        fn drop(&mut self) {
            let _ = unsafe { CloseHandle(self.handle) };
        }
    }

    /// One picture section, with its writer.
    struct Surface {
        shm: Shm,
        width: u32,
        height: u32,
        publisher: Publisher,
        prev: Vec<u8>,  // the last picture published
        spare: Vec<u8>, // the buffer the next picture is read into
    }

    impl Surface {
        fn create(name: &str, width: u32, height: u32) -> Result<Surface, String> {
            let shm = Shm::create(name, surface_bytes(width, height))?;
            shm.u32_at(OFF_VERSION).store(SURFACE_VERSION, Ordering::Relaxed);
            shm.u32_at(OFF_WIDTH).store(width, Ordering::Relaxed);
            shm.u32_at(OFF_HEIGHT).store(height, Ordering::Relaxed);
            shm.u32_at(OFF_STRIDE).store(width * 4, Ordering::Relaxed);
            shm.u32_at(OFF_MIDDLE).store(Publisher::INITIAL_MIDDLE, Ordering::Relaxed);
            shm.u32_at(OFF_MAGIC).store(SURFACE_MAGIC, Ordering::Release);
            Ok(Surface { shm, width, height, publisher: Publisher::new(), prev: vec![0; width as usize * 4 * height as usize], spare: Vec::new() })
        }

        /// Writes a mapped picture (`pitch` bytes a row) into the back slot and publishes it. False when nothing
        /// changed (nothing is published then).
        fn put(&mut self, src: *const u8, pitch: usize) -> bool {
            let stride = self.width as usize * 4;
            let size = stride * self.height as usize;
            let mut cur = std::mem::take(&mut self.spare);
            cur.resize(size, 0);
            for y in 0..self.height as usize {
                unsafe { std::ptr::copy_nonoverlapping(src.add(y * pitch), cur.as_mut_ptr().add(y * stride), stride) };
            }
            let changed = diff_rect(&self.prev, &cur, self.width, self.height, stride);
            if changed.is_empty() && self.shm.u32_at(OFF_PUBLISHED).load(Ordering::Relaxed) > 0 {
                self.spare = cur;
                return false;
            }
            // The first picture is all new (the reader's slot holds zeros).
            let changed = if self.shm.u32_at(OFF_PUBLISHED).load(Ordering::Relaxed) == 0 {
                DirtyRect::full(self.width, self.height)
            } else {
                changed
            };
            let at = HEADER_BYTES + self.publisher.back as usize * size;
            self.shm.bytes_mut()[at..at + size].copy_from_slice(&cur);
            let shm = &self.shm;
            let seq = shm.u32_at(OFF_PUBLISHED).load(Ordering::Relaxed).wrapping_add(1);
            self.publisher.publish(shm.u32_at(OFF_MIDDLE), changed, |slot, r| {
                let o = OFF_DIRTY + slot as usize * 16;
                shm.u32_at(o).store(r.left as u32, Ordering::Relaxed);
                shm.u32_at(o + 4).store(r.top as u32, Ordering::Relaxed);
                shm.u32_at(o + 8).store(r.right as u32, Ordering::Relaxed);
                shm.u32_at(o + 12).store(r.bottom as u32, Ordering::Relaxed);
                // These words belong to the slot, not the mutable middle/global counter. The same
                // release swap that publishes pixels also publishes their metadata to the taker.
                let mut tick = 0i64;
                // SAFETY: QPC only writes to this live i64. Zero denotes an unavailable timestamp.
                let ts = if unsafe { QueryPerformanceCounter(&mut tick) }.is_ok() { tick as u64 } else { 0 };
                let m = OFF_FRAME_META + slot as usize * FRAME_META_BYTES;
                shm.u32_at(m).store(seq, Ordering::Relaxed);
                shm.u32_at(m + 4).store(ts as u32, Ordering::Relaxed);
                shm.u32_at(m + 8).store((ts >> 32) as u32, Ordering::Relaxed);
            });
            shm.u32_at(OFF_PUBLISHED).fetch_add(1, Ordering::Relaxed);
            self.spare = std::mem::replace(&mut self.prev, cur);
            true
        }
    }

    /// What the game is told about a new picture section: its name, size and the frame event's name.
    pub struct Announce {
        pub section: String,
        pub width: u32,
        pub height: u32,
    }

    struct CaptureState {
        device: ID3D11Device,
        context: ID3D11DeviceContext,
        rt_device: IDirect3DDevice,
        staging: Option<(ID3D11Texture2D, u32, u32)>,
        surface: Option<Surface>,
        generation: u32,
        pool_size: SizeInt32,
    }
    // The D3D11 device is free-threaded; the immediate context is not, and is only used under the Mutex around this.
    unsafe impl Send for CaptureState {}

    /// Captures one window with Windows.Graphics.Capture into picture sections.
    pub struct Capture {
        _session: GraphicsCaptureSession,
        _pool: Direct3D11CaptureFramePool,
        _item: GraphicsCaptureItem,
    }

    impl Drop for Capture {
        /// Stops the capture (the in-game mode gave way to the window mode): no more pictures, no more FROM_SURFACE.
        fn drop(&mut self) {
            let _ = self._session.Close();
            let _ = self._pool.Close();
        }
    }

    impl Capture {
        /// Starts capturing `hwnd`. Each new section goes to `announce`; each new picture sets `frame_event`.
        pub fn start(
            hwnd: isize,
            prefix: String,
            frame_event: Arc<Event>,
            announce: impl Fn(Announce) + Send + 'static,
            log: impl Fn(String) + Send + 'static,
        ) -> Result<Capture, String> {
            if !GraphicsCaptureSession::IsSupported().unwrap_or(false) {
                return Err("Windows.Graphics.Capture is not supported on this Windows".into());
            }
            unsafe {
                let mut device = None;
                let mut context = None;
                D3D11CreateDevice(
                    None,
                    D3D_DRIVER_TYPE_HARDWARE,
                    HMODULE::default(),
                    D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                    None,
                    D3D11_SDK_VERSION,
                    Some(&mut device),
                    None,
                    Some(&mut context),
                )
                .map_err(|e| format!("no D3D11 device: {e}"))?;
                let device: ID3D11Device = device.ok_or("no D3D11 device")?;
                let context: ID3D11DeviceContext = context.ok_or("no D3D11 context")?;
                let dxgi: IDXGIDevice = device.cast().map_err(|e| e.to_string())?;
                let rt_device: IDirect3DDevice =
                    CreateDirect3D11DeviceFromDXGIDevice(&dxgi).and_then(|i| i.cast()).map_err(|e| e.to_string())?;
                let interop = windows::core::factory::<GraphicsCaptureItem, IGraphicsCaptureItemInterop>()
                    .map_err(|e| e.to_string())?;
                let item: GraphicsCaptureItem = interop
                    .CreateForWindow(HWND(hwnd as *mut c_void))
                    .map_err(|e| format!("cannot capture the page window: {e}"))?;
                let size = item.Size().map_err(|e| e.to_string())?;
                let pool = Direct3D11CaptureFramePool::CreateFreeThreaded(
                    &rt_device,
                    DirectXPixelFormat::B8G8R8A8UIntNormalized,
                    2,
                    size,
                )
                .map_err(|e| e.to_string())?;
                let session = pool.CreateCaptureSession(&item).map_err(|e| e.to_string())?;
                let _ = session.SetIsCursorCaptureEnabled(false);
                // Windows 11: no yellow frame around the (off-screen) window. Older ones draw it where nobody looks.
                let _ = session.SetIsBorderRequired(false);
                // Windows 11 24H2 and later give at most ~60 pictures a second unless told otherwise, whatever the
                // screen's rate (measured here: 54 a second with a 239 Hz screen). Older ones have no such limit
                // (and no such property: the call fails and nothing changes). A page that does not change still
                // costs nothing: there is no picture then.
                let _ = session.SetMinUpdateInterval(windows::Foundation::TimeSpan { Duration: MIN_PICTURE_INTERVAL_100NS });
                let state = Arc::new(Mutex::new(CaptureState {
                    device,
                    context,
                    rt_device,
                    staging: None,
                    surface: None,
                    generation: 0,
                    pool_size: size,
                }));
                let handler = windows::Foundation::TypedEventHandler::<Direct3D11CaptureFramePool, windows::core::IInspectable>::new(
                    move |pool, _| {
                        let Some(pool) = pool.as_ref() else { return Ok(()) };
                        let mut st = state.lock().unwrap();
                        if let Err(e) = on_frame(&mut st, pool, &prefix, &frame_event, &announce) {
                            log(format!("capture: {e}"));
                        }
                        Ok(())
                    },
                );
                pool.FrameArrived(&handler).map_err(|e| e.to_string())?;
                session.StartCapture().map_err(|e| format!("cannot start the capture: {e}"))?;
                Ok(Capture { _session: session, _pool: pool, _item: item })
            }
        }
    }

    fn on_frame(
        st: &mut CaptureState,
        pool: &Direct3D11CaptureFramePool,
        prefix: &str,
        frame_event: &Event,
        announce: &impl Fn(Announce),
    ) -> Result<(), String> {
        let e = |e: windows::core::Error| e.to_string();
        // None waiting: the call for the one before took this one too (below).
        let Ok(mut frame) = pool.TryGetNextFrame() else { return Ok(()) };
        // Only the newest picture matters: one with a newer behind it (the copy before this was slow) is let go, so
        // the game never gets an older one first.
        while let Ok(newer) = pool.TryGetNextFrame() {
            let _ = frame.Close();
            frame = newer;
        }
        let size = frame.ContentSize().map_err(e)?;
        if size.Width <= 0 || size.Height <= 0 {
            return Ok(());
        }
        if size != st.pool_size {
            // The window changed size: the pool follows, and this picture (the old size) is dropped.
            st.pool_size = size;
            pool.Recreate(&st.rt_device, DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size).map_err(e)?;
            return Ok(());
        }
        let access: IDirect3DDxgiInterfaceAccess = frame.Surface().map_err(e)?.cast().map_err(e)?;
        let texture: ID3D11Texture2D = unsafe { access.GetInterface() }.map_err(e)?;
        let mut desc = D3D11_TEXTURE2D_DESC::default();
        unsafe { texture.GetDesc(&mut desc) };
        // The texture can be bigger than the content (the pool's buffers keep their size): take the content.
        let (w, h) = ((size.Width as u32).min(desc.Width), (size.Height as u32).min(desc.Height));
        if st.staging.as_ref().map(|s| (s.1, s.2)) != Some((desc.Width, desc.Height)) {
            let sd = D3D11_TEXTURE2D_DESC {
                Width: desc.Width,
                Height: desc.Height,
                MipLevels: 1,
                ArraySize: 1,
                Format: DXGI_FORMAT_B8G8R8A8_UNORM,
                SampleDesc: DXGI_SAMPLE_DESC { Count: 1, Quality: 0 },
                Usage: D3D11_USAGE_STAGING,
                BindFlags: D3D11_BIND_FLAG(0).0 as u32,
                CPUAccessFlags: D3D11_CPU_ACCESS_READ.0 as u32,
                MiscFlags: D3D11_RESOURCE_MISC_FLAG(0).0 as u32,
            };
            let mut tex = None;
            unsafe { st.device.CreateTexture2D(&sd, None, Some(&mut tex)) }.map_err(e)?;
            st.staging = Some((tex.ok_or("no staging texture")?, desc.Width, desc.Height));
        }
        let mut made = None;
        if st.surface.as_ref().map(|s| (s.width, s.height)) != Some((w, h)) {
            st.generation += 1;
            let name = format!("{prefix}-{}", st.generation);
            st.surface = Some(Surface::create(&name, w, h)?);
            made = Some(Announce { section: name, width: w, height: h });
        }
        let staging = st.staging.as_ref().unwrap().0.clone();
        unsafe {
            st.context.CopyResource(&staging, &texture);
            let mut mapped = D3D11_MAPPED_SUBRESOURCE::default();
            st.context.Map(&staging, 0, D3D11_MAP_READ, 0, Some(&mut mapped)).map_err(e)?;
            let published = st.surface.as_mut().unwrap().put(mapped.pData as *const u8, mapped.RowPitch as usize);
            st.context.Unmap(&staging, 0);
            // Told only now, with the picture in it: the game shows the old section's until then, so the pages do not
            // blink when the window changes size or a sprite sheet comes or goes.
            if let Some(made) = made {
                announce(made);
            }
            if published {
                frame_event.set();
            }
        }
        Ok(())
    }

    /// The input ring's reader.
    pub struct InputRing {
        pub shm: Shm,
        pub event: Event,
    }

    impl InputRing {
        pub fn create(section: &str, event: &str) -> Result<InputRing, String> {
            let shm = Shm::create(section, input_bytes())?;
            shm.u32_at(4).store(INPUT_VERSION, Ordering::Relaxed);
            shm.u32_at(8).store(INPUT_CAPACITY, Ordering::Relaxed);
            shm.u32_at(12).store(INPUT_EVENT_BYTES as u32, Ordering::Relaxed);
            shm.u32_at(0).store(INPUT_MAGIC, Ordering::Release);
            Ok(InputRing { shm, event: Event::create(event)? })
        }

        /// Waits up to `ms` for the game to say there is input, then takes all there is.
        pub fn read(&self, ms: u32, out: &mut Vec<InputEvent>) {
            self.event.wait(ms);
            let head = self.shm.u32_at(IN_OFF_HEAD).load(Ordering::Acquire);
            let tail = self.shm.u32_at(IN_OFF_TAIL).load(Ordering::Relaxed);
            let events = &self.shm.bytes()[IN_OFF_EVENTS..];
            let tail = drain_ring(events, INPUT_CAPACITY, head, tail, out);
            self.shm.u32_at(IN_OFF_TAIL).store(tail, Ordering::Release);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn pic(w: u32, h: u32, f: impl Fn(u32, u32) -> u32) -> Vec<u8> {
        let mut v = Vec::with_capacity((w * h * 4) as usize);
        for y in 0..h {
            for x in 0..w {
                v.extend_from_slice(&f(x, y).to_le_bytes());
            }
        }
        v
    }

    #[test]
    fn diff_finds_the_changed_box() {
        let a = pic(16, 9, |_, _| 0);
        assert!(diff_rect(&a, &a, 16, 9, 64).is_empty());
        let b = pic(16, 9, |x, y| if (3..7).contains(&x) && (2..5).contains(&y) { 0xFF00_00FF } else { 0 });
        assert_eq!(diff_rect(&a, &b, 16, 9, 64), DirtyRect { left: 3, top: 2, right: 7, bottom: 5 });
        // Two changes far apart: one box around both.
        let c = pic(16, 9, |x, y| if (x, y) == (0, 8) || (x, y) == (15, 0) { 1 } else { 0 });
        assert_eq!(diff_rect(&a, &c, 16, 9, 64), DirtyRect { left: 0, top: 0, right: 16, bottom: 9 });
    }

    #[test]
    fn diff_ignores_the_padding_past_the_width() {
        // stride 80 for a 16-pixel row: the 16 bytes past it are not the picture.
        let mut a = vec![0u8; 80 * 2];
        let b = a.clone();
        a[70] = 9;
        assert!(diff_rect(&a, &b, 16, 2, 80).is_empty());
    }

    #[test]
    fn union_keeps_both() {
        let a = DirtyRect { left: 1, top: 1, right: 3, bottom: 3 };
        let b = DirtyRect { left: 5, top: 0, right: 6, bottom: 2 };
        assert_eq!(a.union(b), DirtyRect { left: 1, top: 0, right: 6, bottom: 3 });
        assert_eq!(DirtyRect::default().union(b), b);
        assert_eq!(a.union(DirtyRect::default()), a);
    }

    #[test]
    fn triple_buffer_never_hands_out_the_writers_slot() {
        let middle = AtomicU32::new(Publisher::INITIAL_MIDDLE);
        let mut w = Publisher::new();
        let mut r = Taker::new();
        let mut dirty = [DirtyRect::default(); 3];
        assert_eq!(r.take(&middle), None, "nothing published yet");
        for round in 0..50u32 {
            let rect = DirtyRect { left: round as i32, top: 0, right: round as i32 + 1, bottom: 1 };
            w.publish(&middle, rect, |s, d| dirty[s as usize] = d);
            if round % 3 != 0 {
                let slot = r.take(&middle).unwrap();
                assert_ne!(slot, w.back, "the reader got the slot being written");
                // The three slots are always three different ones.
                let m = middle.load(Ordering::Relaxed) & 3;
                let mut all = [slot, w.back, m];
                all.sort();
                assert_eq!(all, [0, 1, 2]);
            }
        }
    }

    #[test]
    fn a_skipped_picture_keeps_its_changes() {
        let middle = AtomicU32::new(Publisher::INITIAL_MIDDLE);
        let mut w = Publisher::new();
        let mut r = Taker::new();
        let mut dirty = [DirtyRect::default(); 3];
        let a = DirtyRect { left: 0, top: 0, right: 2, bottom: 2 };
        let b = DirtyRect { left: 10, top: 10, right: 12, bottom: 12 };
        let c = DirtyRect { left: 20, top: 20, right: 21, bottom: 21 };
        w.publish(&middle, a, |s, d| dirty[s as usize] = d);
        w.publish(&middle, b, |s, d| dirty[s as usize] = d); // the reader never took a
        let slot = r.take(&middle).unwrap() as usize;
        assert_eq!(dirty[slot], a.union(b));
        w.publish(&middle, c, |s, d| dirty[s as usize] = d); // taken: only c's own change
        let slot = r.take(&middle).unwrap() as usize;
        assert_eq!(dirty[slot], c);
        assert_eq!(r.take(&middle), None);
    }

    #[test]
    fn ring_drains_in_order_and_wraps() {
        let cap = 8u32;
        let mut events = vec![0u8; cap as usize * INPUT_EVENT_BYTES];
        let mut head = u32::MAX - 2; // about to wrap
        let tail0 = head;
        for i in 0..5u32 {
            let e = InputEvent { kind: EV_CHAR, a: 0x41 + i, ..Default::default() };
            let at = (head & (cap - 1)) as usize * 16;
            events[at..at + 16].copy_from_slice(&e.encode());
            head = head.wrapping_add(1);
        }
        let mut out = Vec::new();
        let tail = drain_ring(&events, cap, head, tail0, &mut out);
        assert_eq!(tail, head);
        assert_eq!(out.iter().map(|e| e.a).collect::<Vec<_>>(), vec![0x41, 0x42, 0x43, 0x44, 0x45]);
        // A head too far ahead (writer gone wrong) skips to the newest `cap`.
        out.clear();
        let tail = drain_ring(&events, cap, 100, 0, &mut out);
        assert_eq!((tail, out.len()), (100, 8));
    }

    #[test]
    fn event_round_trips() {
        let e = InputEvent { kind: EV_WHEEL, flags: 1, mods: 0x0102, a: (-240i32) as u32, x: -5, y: 1080 };
        assert_eq!(InputEvent::decode(&e.encode()), e);
    }

    fn key(kind: u8, vk: u32, scan: u32, ext: bool, ch: char, mods: u16) -> InputEvent {
        InputEvent { kind, mods, a: vk | scan << 8 | (ext as u32) << 16, x: ch as i32, ..Default::default() }
    }

    #[test]
    fn keys_become_key_events() {
        let mut t = Translator::new(500);
        let calls = t.translate(
            &[
                key(EV_KEY_DOWN, 0x41, 0x1E, false, 'a', 0),
                InputEvent { kind: EV_CHAR, a: 'a' as u32, ..Default::default() },
                key(EV_KEY_UP, 0x41, 0x1E, false, 'a', 0),
            ],
            1.0,
            0,
        );
        assert_eq!(calls.len(), 3);
        assert!(calls[0].params.contains(r#""type":"rawKeyDown""#));
        assert!(calls[0].params.contains(r#""key":"a""#));
        assert!(calls[0].params.contains(r#""code":"KeyA""#));
        assert!(calls[0].params.contains(r#""windowsVirtualKeyCode":65"#));
        assert!(calls[1].params.contains(r#""type":"char""#) && calls[1].params.contains(r#""text":"a""#));
        assert!(calls[2].params.contains(r#""type":"keyUp""#));
    }

    #[test]
    fn named_keys_and_locations() {
        let mut t = Translator::new(500);
        let c = t.translate(&[key(EV_KEY_DOWN, 0x0D, 0x1C, true, '\r', 0)], 1.0, 0);
        assert!(c[0].params.contains(r#""key":"Enter""#) && c[0].params.contains(r#""code":"NumpadEnter""#));
        assert!(c[0].params.contains(r#""location":3"#) && c[0].params.contains(r#""isKeypad":true"#));
        let c = t.translate(&[key(EV_KEY_DOWN, 0x11, 0x1D, true, '\0', MOD_CTRL)], 1.0, 0);
        assert!(c[0].params.contains(r#""code":"ControlRight""#) && c[0].params.contains(r#""location":2"#));
        assert!(c[0].params.contains(r#""modifiers":2"#));
        let c = t.translate(&[key(EV_KEY_DOWN, 0x26, 0x48, true, '\0', 0)], 1.0, 0);
        assert!(c[0].params.contains(r#""key":"ArrowUp""#) && c[0].params.contains(r#""code":"ArrowUp""#));
        let c = t.translate(&[key(EV_KEY_DOWN, 0x75, 0x40, false, '\0', 0)], 1.0, 0);
        assert!(c[0].params.contains(r#""key":"F6""#) && c[0].params.contains(r#""code":"F6""#));
        // A key the layout makes nothing with and that has no name.
        let c = t.translate(&[key(EV_KEY_DOWN, 0xE2, 0x56, false, '\0', 0)], 1.0, 0);
        assert!(c[0].params.contains(r#""key":"Unidentified""#) && c[0].params.contains(r#""code":"IntlBackslash""#));
        // The quote key on a layout where it makes a quote: escaped in JSON.
        let c = t.translate(&[key(EV_KEY_DOWN, 0xDE, 0x28, false, '"', MOD_SHIFT)], 1.0, 0);
        assert!(c[0].params.contains(r#""key":"\"""#));
    }

    #[test]
    fn chars_skip_controls_but_keep_enter_and_join_surrogates() {
        let mut t = Translator::new(500);
        let ch = |u: u32| InputEvent { kind: EV_CHAR, a: u, ..Default::default() };
        let c = t.translate(&[ch(0x08), ch(0x1B), ch(0x0D), ch(0x7F), ch(0xE9)], 1.0, 0);
        assert_eq!(c.len(), 2);
        assert!(c[0].params.contains(r#""text":"\u000d""#));
        assert!(c[1].params.contains("\"text\":\"\u{e9}\""));
        // U+1F600 comes as D83D DE00, possibly split between two batches.
        let c = t.translate(&[ch(0xD83D)], 1.0, 0);
        assert!(c.is_empty());
        let c = t.translate(&[ch(0xDE00)], 1.0, 0);
        assert!(c[0].params.contains("\"text\":\"\u{1F600}\""));
        // A lone low surrogate is dropped.
        assert!(t.translate(&[ch(0xDE00)], 1.0, 0).is_empty());
    }

    #[test]
    fn mouse_moves_coalesce_and_scale_to_css_pixels() {
        let mut t = Translator::new(500);
        let mv = |x, y| InputEvent { kind: EV_MOVE, x, y, ..Default::default() };
        let down = InputEvent { kind: EV_BUTTON_DOWN, a: 0, x: 300, y: 150, mods: 1 << 8, ..Default::default() };
        let c = t.translate(&[mv(1, 1), mv(2, 2), mv(300, 150), down, mv(301, 151), mv(302, 152)], 1.5, 0);
        assert_eq!(c.len(), 3);
        assert!(c[0].params.contains(r#""x":200,"y":100"#));
        assert!(c[1].params.contains(r#""type":"mousePressed""#) && c[1].params.contains(r#""button":"left""#));
        assert!(c[1].params.contains(r#""buttons":1"#) && c[1].params.contains(r#""clickCount":1"#));
        assert!(c[2].params.contains(r#""x":201.33,"y":101.33"#));
    }

    #[test]
    fn double_clicks_count() {
        let mut t = Translator::new(500);
        let b = |kind, x| InputEvent { kind, a: 0, x, y: 10, ..Default::default() };
        let c = t.translate(&[b(EV_BUTTON_DOWN, 10), b(EV_BUTTON_UP, 10)], 1.0, 1000);
        assert!(c[1].params.contains(r#""clickCount":1"#));
        let c = t.translate(&[b(EV_BUTTON_DOWN, 12), b(EV_BUTTON_UP, 12)], 1.0, 1200);
        assert!(c[0].params.contains(r#""clickCount":2"#) && c[1].params.contains(r#""clickCount":2"#));
        // Too late, too far, or another button: one again.
        let c = t.translate(&[b(EV_BUTTON_DOWN, 12)], 1.0, 2000);
        assert!(c[0].params.contains(r#""clickCount":1"#));
        let c = t.translate(&[b(EV_BUTTON_DOWN, 40)], 1.0, 2100);
        assert!(c[0].params.contains(r#""clickCount":1"#));
        let r = InputEvent { kind: EV_BUTTON_DOWN, a: 1, x: 40, y: 10, ..Default::default() };
        let c = t.translate(&[r], 1.0, 2200);
        assert!(c[0].params.contains(r#""button":"right""#) && c[0].params.contains(r#""clickCount":1"#));
    }

    #[test]
    fn wheel_notches_scroll_100_css_pixels() {
        let mut t = Translator::new(500);
        let w = InputEvent { kind: EV_WHEEL, a: 120, x: 0, y: 0, ..Default::default() };
        let c = t.translate(&[w], 1.0, 0);
        assert!(c[0].params.contains(r#""deltaX":0,"deltaY":-100"#));
        let h = InputEvent { kind: EV_WHEEL, flags: 1, a: (-240i32) as u32, ..Default::default() };
        let c = t.translate(&[h], 1.0, 0);
        assert!(c[0].params.contains(r#""deltaX":-200,"deltaY":0"#));
    }

    #[test]
    fn unknown_button_and_kind_are_ignored() {
        let mut t = Translator::new(500);
        let c = t.translate(
            &[InputEvent { kind: EV_BUTTON_DOWN, a: 9, ..Default::default() }, InputEvent { kind: 99, ..Default::default() }],
            1.0,
            0,
        );
        assert!(c.is_empty());
    }

    /// The layouts are written twice, here and in client/nui_surface.h (vimp.asi): the numbers must agree.
    #[test]
    fn layouts_match_the_game_side() {
        let h = include_str!("../../client/nui_surface.h");
        let has = |s: &str| h.contains(s);
        assert!(has(&format!("kSurfaceMagic = 0x{SURFACE_MAGIC:08X}u")));
        assert!(has(&format!("kSurfaceVersion = {SURFACE_VERSION};")));
        assert!(has(&format!("kHeaderBytes = {HEADER_BYTES};")));
        assert!(has(&format!("kFresh = {FRESH};")));
        assert!(has(&format!(
            "kOffMagic = {OFF_MAGIC}, kOffVersion = {OFF_VERSION}, kOffWidth = {OFF_WIDTH}, kOffHeight = {OFF_HEIGHT}, kOffStride = {OFF_STRIDE}, kOffMiddle = {OFF_MIDDLE}"
        )));
        assert!(has(&format!("kOffPublished = {OFF_PUBLISHED}, kOffDirty = {OFF_DIRTY};")));
        assert!(has(&format!("kOffFrameMeta = {OFF_FRAME_META}, kFrameMetaBytes = {FRAME_META_BYTES};")));
        assert!(OFF_FRAME_META + SLOTS as usize * FRAME_META_BYTES <= HEADER_BYTES);
        assert!(has(&format!("kInputMagic = 0x{INPUT_MAGIC:08X}u")));
        assert!(has(&format!(
            "kInOffCapacity = 8, kInOffHead = {IN_OFF_HEAD}, kInOffTail = {IN_OFF_TAIL}, kInOffDropped = {IN_OFF_DROPPED}, kInOffEvents = {IN_OFF_EVENTS};"
        )));
        assert!(has(&format!("kEventBytes = {INPUT_EVENT_BYTES};")));
        assert!(has(&format!(
            "EV_KEY_DOWN = {EV_KEY_DOWN}, EV_KEY_UP = {EV_KEY_UP}, EV_CHAR = {EV_CHAR}, EV_MOVE = {EV_MOVE}, EV_BUTTON_DOWN = {EV_BUTTON_DOWN}, EV_BUTTON_UP = {EV_BUTTON_UP}, EV_WHEEL = {EV_WHEEL}"
        )));
        assert!(has(&format!("MODS_ALT = {MOD_ALT}, MODS_CTRL = {MOD_CTRL}, MODS_META = {MOD_META}, MODS_SHIFT = {MOD_SHIFT}")));
        // The reader starts on slot 2 and the writer on 0, so middle must start at 1.
        assert!(has("`front` starts at 2") && Publisher::INITIAL_MIDDLE == 1 && Publisher::new().back == 0);
    }

    #[test]
    fn surface_bytes_has_three_slots() {
        assert_eq!(surface_bytes(1920, 1080), 4096 + 3 * 1920 * 1080 * 4);
    }
}
