// vimp.exe's Windows resources: icon (cli/vimp.ico, resource 1: also the window's and the taskbar's, see
// cli/src/window.rs), application manifest (asInvoker) and VERSIONINFO. See packaging/winres.rs.
include!("../packaging/winres.rs");

fn main() {
    locales();
    winres::embed(winres::Exe {
        file: "vimp.exe",
        description: "VI:MP launcher (server list, host, updates)",
        icon: Some("vimp.ico"),
        gui: true,
    });
}

// The launcher's languages (launcher/locales/*.json, docs/TRANSLATING.md): every file in that folder goes into
// vimp.exe, so a new language is one JSON file (and a line in languages.json), no Rust. cli/src/locales.rs
// includes the list this writes.
fn locales() {
    let dir = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../launcher/locales");
    println!("cargo:rerun-if-changed={}", dir.display());
    let mut files: Vec<_> = std::fs::read_dir(&dir)
        .map(|d| d.filter_map(Result::ok).map(|e| e.path()).filter(|p| p.extension().is_some_and(|x| x == "json")).collect())
        .unwrap_or_default();
    files.sort();
    let mut out = String::from("&[\n");
    for f in &files {
        let name = f.file_name().unwrap().to_string_lossy();
        out += &format!("    ({:?}, include_bytes!({:?}) as &[u8]),\n", format!("launcher/locales/{name}"), f.display().to_string());
    }
    out += "]\n";
    std::fs::write(std::path::Path::new(&std::env::var("OUT_DIR").unwrap()).join("locales.rs"), out).unwrap();
}
