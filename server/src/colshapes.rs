use std::collections::HashMap;

use vimp_proto::{ENTITY_PED, ENTITY_PLAYER, ENTITY_VEHICLE};

pub const CIRCLE: u8 = 1;
pub const CUBOID: u8 = 2;
pub const CYLINDER: u8 = 3;
pub const POLYGON: u8 = 4;
pub const RECTANGLE: u8 = 5;
pub const SPHERE: u8 = 6;

const TYPES: u8 = 14;
const CELL: f64 = 64.0;
const MAX_CELLS: f64 = 64.0;

fn cell(v: f64) -> i32 {
    (v / CELL).floor() as i32
}

fn type_of(kind: u8) -> u8 {
    match kind {
        ENTITY_PLAYER => 11,
        ENTITY_PED => 6,
        ENTITY_VEHICLE => 0,
        _ => 5,
    }
}

#[derive(Debug)]
struct Shape {
    id: i32,
    resource: String,
    kind: u8,
    data: Vec<f64>,
    low: [f64; 3],
    high: [f64; 3],
    turn: (f64, f64),
    unseen: u16,
}

fn bounds(kind: u8, data: &[f64], turn: (f64, f64)) -> Option<([f64; 3], [f64; 3])> {
    if !data.iter().all(|v| v.abs() <= f64::from(f32::MAX)) {
        return None;
    }
    let (middle, half) = match (kind, data) {
        (CIRCLE, &[x, y, r]) => ([x, y, 0.0], [r, r, f64::INFINITY]),
        (CUBOID, &[x, y, z, w, d, h]) => ([x, y, z], [w / 2.0, d / 2.0, h / 2.0]),
        (CYLINDER, &[x, y, z, r, h]) => ([x, y, z], [r, r, h / 2.0]),
        (RECTANGLE, &[x, y, _, w, d, _]) if w > 0.0 && d > 0.0 => {
            let (sin, cos) = (turn.0.abs() / 2.0, turn.1.abs() / 2.0);
            ([x, y, 0.0], [w * cos + d * sin, w * sin + d * cos, f64::INFINITY])
        }
        (SPHERE, &[x, y, z, r]) => ([x, y, z], [r, r, r]),
        (POLYGON, &[low, high, ref points @ ..]) if points.len() >= 6 && points.len() % 2 == 0 && low <= high => {
            let (mut a, mut b) = ([f64::INFINITY, f64::INFINITY, low], [f64::NEG_INFINITY, f64::NEG_INFINITY, high]);
            for p in points.chunks_exact(2) {
                for i in 0..2 {
                    a[i] = a[i].min(p[i]);
                    b[i] = b[i].max(p[i]);
                }
            }
            return Some((a, b));
        }
        _ => return None,
    };
    half.iter().all(|&h| h > 0.0).then(|| (std::array::from_fn(|i| middle[i] - half[i]), std::array::from_fn(|i| middle[i] + half[i])))
}

impl Shape {
    fn contains(&self, p: [f64; 3]) -> bool {
        if !(0..3).all(|i| self.low[i] <= p[i] && p[i] <= self.high[i]) {
            return false;
        }
        let d = &self.data;
        let square = |i: usize| (p[i] - d[i]) * (p[i] - d[i]);
        match self.kind {
            CIRCLE => square(0) + square(1) <= d[2] * d[2],
            CYLINDER => square(0) + square(1) <= d[3] * d[3],
            SPHERE => square(0) + square(1) + square(2) <= d[3] * d[3],
            RECTANGLE => {
                let (x, y, (sin, cos)) = (p[0] - d[0], p[1] - d[1], self.turn);
                (x * cos + y * sin).abs() <= d[3] / 2.0 && (y * cos - x * sin).abs() <= d[4] / 2.0
            }
            POLYGON => {
                let points = &d[2..];
                let (mut inside, mut j) = (false, points.len() - 2);
                for i in (0..points.len()).step_by(2) {
                    let (ax, ay, bx, by) = (points[i], points[i + 1], points[j], points[j + 1]);
                    if (ay > p[1]) != (by > p[1]) && p[0] < (bx - ax) * (p[1] - ay) / (by - ay) + ax {
                        inside = !inside;
                    }
                    j = i;
                }
                inside
            }
            _ => true,
        }
    }
}

#[derive(Debug, Default)]
struct Index {
    wide: Vec<usize>,
    cells: HashMap<(i32, i32), Vec<usize>>,
}

impl Index {
    fn of(shapes: &[Shape]) -> Index {
        let mut index = Index::default();
        for (i, s) in shapes.iter().enumerate() {
            let span = |a: usize| (s.high[a] / CELL).floor() - (s.low[a] / CELL).floor() + 1.0;
            if span(0) * span(1) > MAX_CELLS {
                index.wide.push(i);
                continue;
            }
            for x in cell(s.low[0])..=cell(s.high[0]) {
                for y in cell(s.low[1])..=cell(s.high[1]) {
                    index.cells.entry((x, y)).or_default().push(i);
                }
            }
        }
        index
    }

    fn around(&self, p: [f64; 3]) -> impl Iterator<Item = usize> + '_ {
        let cell = self.cells.get(&(cell(p[0]), cell(p[1])));
        self.wide.iter().chain(cell.into_iter().flatten()).copied()
    }
}

#[derive(Debug)]
struct Seen {
    entity: u16,
    kind: u8,
    pos: [f32; 3],
    inside: Vec<i32>,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Crossing {
    pub enter: bool,
    pub entity: u16,
    pub shape: i32,
}

#[derive(Debug, Default)]
pub struct Colshapes {
    last: i32,
    shapes: Vec<Shape>,
    index: Index,
    seen: Vec<Seen>,
    changed: bool,
}

impl Colshapes {
    pub fn create(&mut self, resource: &str, kind: u8, data: Vec<f64>) -> i32 {
        let turn = if kind == RECTANGLE { data.get(5).map_or((0.0, 1.0), |h| h.sin_cos()) } else { (0.0, 1.0) };
        let (Some((low, high)), Some(id)) = (bounds(kind, &data, turn), self.last.checked_add(1)) else { return -1 };
        self.last = id;
        self.shapes.push(Shape { id, resource: resource.to_string(), kind, data, low, high, turn, unseen: 0 });
        self.changed = true;
        id
    }

    fn find(&self, id: i32) -> Option<&Shape> {
        self.shapes.binary_search_by_key(&id, |s| s.id).ok().map(|i| &self.shapes[i])
    }

    pub fn delete(&mut self, id: i32) {
        self.drop_where(|s| s.id == id);
    }

    pub fn resource_stopped(&mut self, resource: &str) {
        self.drop_where(|s| s.resource == resource);
    }

    fn drop_where(&mut self, gone: impl Fn(&Shape) -> bool) {
        let before = self.shapes.len();
        self.shapes.retain(|s| !gone(s));
        self.changed |= self.shapes.len() != before;
    }

    pub fn exists(&self, id: i32) -> bool {
        self.find(id).is_some()
    }

    pub fn kind(&self, id: i32) -> u8 {
        self.find(id).map_or(0, |s| s.kind)
    }

    pub fn data(&self, id: i32, kind: u8) -> Option<&[f64]> {
        self.find(id).filter(|s| s.kind == kind).map(|s| s.data.as_slice())
    }

    pub fn contains(&self, id: i32, p: [f64; 3]) -> bool {
        self.find(id).is_some_and(|s| s.contains(p))
    }

    pub fn detect(&mut self, id: i32, entity_type: u8, on: bool) {
        let Ok(i) = self.shapes.binary_search_by_key(&id, |s| s.id) else { return };
        if entity_type >= TYPES {
            return;
        }
        let bit = 1 << entity_type;
        let unseen = if on { self.shapes[i].unseen & !bit } else { self.shapes[i].unseen | bit };
        self.changed |= unseen != self.shapes[i].unseen;
        self.shapes[i].unseen = unseen;
    }

    pub fn detects(&self, id: i32, entity_type: u8) -> bool {
        entity_type < TYPES && self.find(id).is_some_and(|s| s.unseen & (1 << entity_type) == 0)
    }

    pub fn step(&mut self, entities: impl Iterator<Item = (u16, u8, Option<[f32; 3]>)>) -> Vec<Crossing> {
        let mut out = Vec::new();
        if self.shapes.is_empty() {
            self.seen.clear();
            return out;
        }
        let changed = std::mem::take(&mut self.changed);
        if changed {
            self.index = Index::of(&self.shapes);
        }
        let (shapes, index) = (&self.shapes, &self.index);
        let there = |id: &i32| shapes.binary_search_by_key(id, |s| s.id).is_ok();
        let left = |out: &mut Vec<Crossing>, s: &Seen| {
            out.extend(s.inside.iter().filter(|id| there(id)).map(|&shape| Crossing { enter: false, entity: s.entity, shape }));
        };
        let mut before = std::mem::take(&mut self.seen).into_iter().peekable();
        let mut now = Vec::with_capacity(before.len() + 8);
        for (entity, kind, pos) in entities {
            while let Some(gone) = before.next_if(|s| s.entity < entity) {
                left(&mut out, &gone);
            }
            let was = before.next_if(|s| s.entity == entity);
            let Some(pos) = pos else {
                if let Some(s) = &was {
                    left(&mut out, s);
                }
                continue;
            };
            let mut s = match was {
                Some(s) if !changed && s.pos == pos && s.kind == kind => {
                    now.push(s);
                    continue;
                }
                Some(s) => s,
                None => Seen { entity, kind, pos, inside: Vec::new() },
            };
            (s.kind, s.pos) = (kind, pos);
            let (p, bit) = (pos.map(f64::from), 1 << type_of(kind));
            let mut inside: Vec<i32> = index.around(p).map(|i| &shapes[i]).filter(|s| s.unseen & bit == 0 && s.contains(p)).map(|s| s.id).collect();
            inside.sort_unstable();
            if inside != s.inside {
                let gone = s.inside.iter().filter(|id| inside.binary_search(id).is_err() && there(id));
                out.extend(gone.map(|&shape| Crossing { enter: false, entity, shape }));
                let new = inside.iter().filter(|id| s.inside.binary_search(id).is_err());
                out.extend(new.map(|&shape| Crossing { enter: true, entity, shape }));
                s.inside = inside;
            }
            now.push(s);
        }
        before.for_each(|s| left(&mut out, &s));
        self.seen = now;
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn kind_of(name: &str) -> u8 {
        ["circle", "cuboid", "cylinder", "polygon", "rectangle", "sphere"].iter().position(|k| *k == name).unwrap() as u8 + 1
    }

    #[test]
    fn shapes_hold_the_points_both_sides_agree_on() {
        let text = std::fs::read_to_string(concat!(env!("CARGO_MANIFEST_DIR"), "/../testdata/colshapes.txt")).unwrap();
        let mut n = 0;
        for line in text.lines() {
            let (shape, want) = line.split_once(" : ").unwrap();
            let (name, numbers) = shape.split_once(' ').unwrap();
            let mut c = Colshapes::default();
            let id = c.create("a", kind_of(name), numbers.split(' ').map(|v| v.parse().unwrap()).collect());
            n += 1;
            if want == "bad" {
                assert_eq!(id, -1, "{line}");
                continue;
            }
            let words: Vec<&str> = want.split(' ').collect();
            let p: [f64; 3] = std::array::from_fn(|i| words[i].parse().unwrap());
            assert_eq!((id, c.contains(id, p)), (1, words[3] == "in"), "{line}");
        }
        assert!(n > 50);
    }

    #[test]
    fn the_index_finds_what_a_scan_finds() {
        let mut s = 12345u64;
        let mut rnd = move |size: f64| {
            s ^= s << 13;
            s ^= s >> 7;
            s ^= s << 17;
            (s % 100_000) as f64 / 100_000.0 * size - size / 2.0
        };
        let mut c = Colshapes::default();
        for i in 0..400 {
            let (x, y) = (rnd(2000.0), rnd(2000.0));
            let size = if i % 40 == 0 { 900.0 } else { 5.0 + rnd(8.0) };
            let data = match i % 4 {
                0 => vec![x, y, size],
                1 => vec![x, y, 0.0, size, size * 2.0, rnd(6.0)],
                2 => vec![x, y, 0.0, size],
                _ => vec![-5.0, 5.0, x, y, x + size, y, x, y - size],
            };
            assert_ne!(c.create("a", [CIRCLE, RECTANGLE, SPHERE, POLYGON][i % 4], data), -1);
        }
        c.create("a", CIRCLE, vec![0.0, 0.0, f64::from(f32::MAX)]);
        let mut met = 0;
        for n in 1..=3000u16 {
            let at = if n == 1 { [f32::MAX, f32::MIN, 0.0] } else { [rnd(2100.0) as f32, rnd(2100.0) as f32, rnd(8.0) as f32] };
            c.seen.clear();
            let found: Vec<i32> = c.step([(n, ENTITY_PLAYER, Some(at))].into_iter()).iter().map(|x| x.shape).collect();
            let scan: Vec<i32> = c.shapes.iter().filter(|s| s.contains(at.map(f64::from))).map(|s| s.id).collect();
            assert_eq!(found, scan, "{at:?}");
            met += found.len();
        }
        assert!(met > 6000, "{met}");
    }

    #[test]
    fn entities_enter_and_leave() {
        let mut c = Colshapes::default();
        assert_eq!(c.step([(1, 1, Some([0.0; 3]))].into_iter()), []);
        let small = c.create("a", SPHERE, vec![0.0, 0.0, 0.0, 5.0]);
        let big = c.create("b", CIRCLE, vec![0.0, 0.0, 50.0]);
        let told = |c: &mut Colshapes, rows: &[(u16, u8, Option<[f32; 3]>)]| -> Vec<(bool, u16, i32)> {
            c.step(rows.iter().copied()).into_iter().map(|x| (x.enter, x.entity, x.shape)).collect()
        };
        let (at, far) = (|x: f32| Some([x, 0.0, 0.0]), Some([900.0, 0.0, 0.0]));
        assert_eq!(told(&mut c, &[(1, 1, at(1.0)), (2, 2, far), (3, 3, None)]), [(true, 1, small), (true, 1, big)]);
        assert_eq!(told(&mut c, &[(1, 1, at(1.0)), (2, 2, far), (3, 3, None)]), []);
        assert_eq!(told(&mut c, &[(1, 1, at(20.0)), (2, 2, at(2.0)), (3, 3, at(30.0))]), [(false, 1, small), (true, 2, small), (true, 2, big), (true, 3, big)]);
        assert_eq!(told(&mut c, &[(2, 2, at(2.0)), (3, 3, None), (4, 1, at(0.0))]), [(false, 1, big), (false, 3, big), (true, 4, small), (true, 4, big)]);

        c.detect(big, 0, false);
        c.detect(big, 14, false);
        assert_eq!((c.detects(big, 0), c.detects(big, 11), c.detects(big, 14), c.detects(99, 0)), (false, true, false, false));
        assert_eq!(told(&mut c, &[(2, 2, at(2.0)), (4, 1, at(0.0))]), [(false, 2, big)]);
        c.detect(big, 0, true);
        assert_eq!(told(&mut c, &[(2, 2, at(2.0)), (4, 1, at(0.0))]), [(true, 2, big)]);

        c.delete(small);
        assert_eq!((c.exists(small), c.kind(small), c.kind(big), c.data(big, SPHERE)), (false, 0, CIRCLE, None));
        assert_eq!(told(&mut c, &[(2, 2, at(2.0)), (4, 1, at(0.0))]), [], "a deleted shape says nothing");
        let again = c.create("a", SPHERE, vec![0.0, 0.0, 0.0, 5.0]);
        assert_eq!((again, told(&mut c, &[(4, 1, at(0.0))])), (3, vec![(false, 2, big), (true, 4, again)]), "a number is never given twice");
        c.resource_stopped("b");
        assert_eq!((c.exists(big), c.exists(again)), (false, true));
        assert_eq!(told(&mut c, &[]), [(false, 4, again)]);
    }
}
