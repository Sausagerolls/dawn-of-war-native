//! Maps the code in a program the user owns and translates it to C.
//! usage: recomp <game folder> <output folder> <program>...
mod il;
mod lift;
mod pe;
use iced_x86::{Decoder, DecoderOptions, FlowControl, Instruction, Mnemonic, OpKind, Register};
use std::collections::{BTreeMap, BTreeSet, HashMap};

#[derive(Default)]
struct Map {
    insns: BTreeMap<u32, u8>,
    functions: BTreeSet<u32>,
    mnemonics: HashMap<Mnemonic, usize>,
    invalid: Vec<u32>,
    tables: usize,
    unresolved_jumps: Vec<u32>,
    /// Code addresses seen as constants but not yet accepted as functions.
    immediates: BTreeSet<u32>,
    /// Exception handler stub -> FuncInfo table.
    eh: BTreeMap<u32, u32>,
    indirect_calls: usize,
    import_calls: usize,
}

/// Reads `jmp [reg*4 + table]` targets until an entry leaves the code section.
fn jump_table(img: &pe::Image, i: &Instruction) -> Vec<u32> {
    if i.op0_kind() != OpKind::Memory || i.memory_index() == Register::None || i.memory_index_scale() != 4 { return vec![]; }
    let t = i.memory_displacement32();
    let entry = |a: u32| img.u32(a).filter(|&v| img.is_code(v) && (img.relocs.is_empty() || img.relocs.contains(&a)));
    // After `neg reg` the index counts down from the last entry: the C library copies memory that way.
    let down = img.bytes((i.ip32()).wrapping_sub(2)).starts_with(&[0xf7, 0xd8 + i.memory_index().number() as u8]);
    let mut all: Vec<u32> = (0..1024).map_while(|k| entry(t + 4 * k)).collect();
    // Where the given address is not an entry itself, the index starts at 1 or is always negative, and both neighbours may be entries.
    let none = all.is_empty();
    if none { all.extend((1..1024).map_while(|k| entry(t + 4 * k))); }
    if down || none { all.extend((1..8).map_while(|k| entry(t - 4 * k))); }
    all
}

fn trace(img: &pe::Image, m: &mut Map, roots: Vec<u32>) {
    let mut work = roots;
    while let Some(start) = work.pop() {
        if !img.is_code(start) || m.insns.contains_key(&start) { continue; }
        let mut dec = Decoder::with_ip(32, img.bytes(start), start as u64, DecoderOptions::NONE);
        while dec.can_decode() {
            let ip = dec.ip() as u32;
            if !img.is_code(ip) || m.insns.contains_key(&ip) { break; }
            let i = dec.decode();
            if i.is_invalid() { m.invalid.push(ip); break; }
            m.insns.insert(ip, i.len() as u8);
            *m.mnemonics.entry(i.mnemonic()).or_default() += 1;
            // Code addresses held as immediates: callbacks, vtable setup, SEH handlers.
            for k in 0..i.op_count() {
                if i.op_kind(k) == OpKind::Immediate32 {
                    let v = i.immediate32();
                    // The relocation table proves which immediates are addresses.
                    let exact = img.relocs.contains(&(ip + i.len() as u32 - 4));
                    if img.is_code(v) { if (exact && (v % 16 == 0 || is_jump(img, v) || matches!(img.bytes(v - 1).first(), Some(0xcc | 0x90 | 0xc3))) && plausible(img, v)) || (img.relocs.is_empty() && likely_function(img, v)) { m.functions.insert(v); work.push(v); } else { m.immediates.insert(v); } }
                }
            }
            match i.flow_control() {
                FlowControl::Call => { let t = i.near_branch32(); m.functions.insert(t); work.push(t); }
                FlowControl::ConditionalBranch => work.push(i.near_branch32()),
                FlowControl::UnconditionalBranch => { work.push(i.near_branch32()); break; }
                FlowControl::IndirectCall => {
                    if i.op0_kind() == OpKind::Memory && img.imports.contains_key(&i.memory_displacement32()) { m.import_calls += 1 } else { m.indirect_calls += 1 }
                }
                FlowControl::IndirectBranch => {
                    let t = jump_table(img, &i);
                    if !t.is_empty() { m.tables += 1; work.extend(t); }
                    else if !(i.op0_kind() == OpKind::Memory && img.imports.contains_key(&i.memory_displacement32())) { m.unresolved_jumps.push(ip); }
                    break;
                }
                FlowControl::Return | FlowControl::Interrupt | FlowControl::Exception => break,
                _ => {}
            }
        }
    }
}

/// True if `v` holds a jump to code or to an imported function, as in the jump lists of incremental links.
fn is_jump(img: &pe::Image, v: u32) -> bool {
    match img.bytes(v) { [0xe9, ..] => img.u32(v + 1).is_some_and(|d| img.is_code(v.wrapping_add(5).wrapping_add(d))), [0xff, 0x25, ..] => img.u32(v + 2).is_some_and(|s| img.imports.contains_key(&s)), _ => false }
}

/// MSVC aligns functions to 16 bytes, after int3 padding or directly after a return.
fn likely_function(img: &pe::Image, v: u32) -> bool { v % 16 == 0 && follows_return(img, v) }

/// Runtime library code is not aligned, so pointers in data only need a return or padding before them.
fn follows_return(img: &pe::Image, v: u32) -> bool {
    let p = img.bytes(v - 3);
    p.len() > 3 && p[3] != 0xcc && (p[2] == 0xcc || p[2] == 0xc3 || (p[0] == 0xc2 && p[2] == 0))
}

/// True if `v` falls inside an instruction that is already decoded.
fn inside(m: &Map, v: u32) -> bool { m.insns.range(..v).next_back().is_some_and(|(&a, &l)| a + l as u32 > v) }

/// Finds C++ exception tables, traces their catch and unwind code, and makes every address
/// a catch block can resume at a function of its own. Returns the number of catch blocks.
fn exceptions(img: &pe::Image, m: &mut Map) -> usize {
    let mut infos = BTreeSet::new();
    for s in img.sections.iter().filter(|s| s.name == ".rdata" || (s.name == ".text" && !img.relocs.is_empty())) {
        infos.extend((s.start..s.end - 3).step_by(4).filter(|&va| img.u32(va).is_some_and(|v| (0x19930520..=0x19930522).contains(&v))));
    }
    // Stubs end in `mov eax, FuncInfo; jmp __CxxFrameHandler3`.
    let mut stubs = vec![];
    for s in img.sections.iter().filter(|s| s.exec) {
        for va in s.start..s.end - 5 {
            if img.bytes(va)[0] == 0xb8 && img.u32(va + 1).is_some_and(|v| infos.contains(&v)) { stubs.push((va, img.u32(va + 1).unwrap())); }
        }
    }
    let mut handlers = vec![];
    let mut roots = vec![];
    let u = |a: u32| img.u32(a).unwrap_or(0);
    let mut after = 0;
    for &(va, info) in &stubs {
        // The stub starts at the nearest referenced address at or before the `mov`.
        // Two stubs can be closer than that, so the search stops at the end of the one before and at padding.
        let low = (va.saturating_sub(48).max(after)..va).rev().find(|&a| img.bytes(a)[0] == 0xcc && img.bytes(a + 1).starts_with(&[0xcc]) || va == a + 1 && img.bytes(a)[0] == 0xcc).map_or(va.saturating_sub(48).max(after), |a| a + 1);
        let start = m.immediates.range(low..=va).next_back().or(m.functions.range(low..=va).next_back()).copied().unwrap_or(va);
        after = va + 5;
        m.eh.insert(start, info);
        roots.push(start);
        for k in 0..u(info + 4) { roots.push(u(u(info + 8) + 8 * k + 4)); }
        for t in 0..u(info + 12) {
            let block = u(info + 16) + 20 * t;
            for h in 0..u(block + 12) { let a = u(u(block + 16) + 16 * h + 12); handlers.push(a); roots.push(a); }
        }
    }
    roots.retain(|&r| img.is_code(r));
    m.functions.extend(&roots);
    trace(img, m, roots);
    // A catch block returns its resume address in eax.
    let mut resume = vec![];
    for &h in &handlers {
        let end = m.functions.range(h + 1..).next().copied().unwrap_or(h + 4096);
        for (&a, _) in m.insns.range(h..end) {
            let i = Decoder::with_ip(32, img.bytes(a), a as u64, DecoderOptions::NONE).decode();
            if i.mnemonic() == Mnemonic::Mov && i.op0_register() == Register::EAX && i.op1_kind() == OpKind::Immediate32 && img.is_code(i.immediate32()) { resume.push(i.immediate32()); }
        }
    }
    m.functions.extend(&resume);
    trace(img, m, resume);
    handlers.len()
}

/// True if `v` starts like compiled code, not like the text and constants that some libraries keep in their code section.
fn plausible(img: &pe::Image, v: u32) -> bool {
    use Mnemonic::*;
    let (b, text) = (img.bytes(v), |c: &u8| (0x20..0x7f).contains(c) || (9..=13).contains(c));
    let run = b.iter().take_while(|c| text(c)).count();
    // Text holds no addresses, so bytes that the loader would adjust prove code: `push address` can look like letters.
    let address = img.relocs.range(v..v + run.clamp(8, 16) as u32).next().is_some() || (v % 16 == 0 && img.bytes(v - 1).first() == Some(&0xcc));
    if !address && (run >= 8 || (run >= 2 && b.get(run) == Some(&0))) { return false; }               // narrow text
    if !address && b.len() > 6 && (0..3).all(|k| text(&b[2 * k]) && b[2 * k] != 0x6a && b[2 * k + 1] == 0) { return false; } // wide text
    let mut dec = Decoder::with_ip(32, img.bytes(v), v as u64, DecoderOptions::NONE);
    for _ in 0..64 {
        let at = dec.position();
        let i = dec.decode();
        if i.is_invalid() || matches!(i.mnemonic(), Outsb | Outsw | Outsd | Insb | Insw | Insd | Arpl | Bound | Daa | Das | Aaa | Aas | Aam | Aad | Int | Int1 | Popa | Pusha | Les | Lds | In | Out | Into | Hlt | Salc | Loopne | Loope | Retf | Iret | Iretd | Cli | Sti | Clc | Stc | Cmc) { return false; }
        if img.bytes(v + at as u32).starts_with(&[0, 0]) || img.bytes(v + at as u32).starts_with(&[0xff, 0xff]) { return false; }
        if matches!(i.flow_control(), FlowControl::Return | FlowControl::UnconditionalBranch | FlowControl::IndirectBranch) { return true; }
    }
    true
}

/// True if the four bytes before `v` are a jump table entry, that is the address of a known instruction.
fn after_table(img: &pe::Image, m: &Map, v: u32) -> bool { img.u32(v - 4).is_some_and(|t| m.insns.contains_key(&t)) }

/// True if `v` opens the way Visual C++ functions do: `push ebp; mov ebp, esp`, or saving `this` in esi.
/// Needed for functions that follow a jump table, where no return instruction marks the start.
fn prologue(img: &pe::Image, v: u32) -> bool { let b = img.bytes(v); b.starts_with(&[0x55, 0x8b, 0xec]) || b.starts_with(&[0x56, 0x8b, 0xf1]) }

/// True if the pointer at `va` has a known function pointer next to it, as in a virtual table.
fn in_table(img: &pe::Image, m: &Map, va: u32) -> bool { [va - 4, va + 4].iter().any(|&a| img.u32(a).is_some_and(|v| m.functions.contains(&v))) }

/// True if `v` directly follows an instruction that never continues (return, jump or int3).
fn after_end(img: &pe::Image, m: &Map, v: u32) -> bool {
    m.insns.range(..v).next_back().is_some_and(|(&a, &l)| a + l as u32 == v && {
        let i = Decoder::with_ip(32, img.bytes(a), a as u64, DecoderOptions::NONE).decode();
        matches!(i.flow_control(), FlowControl::Return | FlowControl::UnconditionalBranch | FlowControl::IndirectBranch | FlowControl::Interrupt)
    })
}

/// Files that are never translated: crash reporting, Steam, setup tools and debugging aids.
const LEFT_OUT: &[&str] = &["bugsplat.dll", "bugsplatrc.dll", "steam_api.dll", "steam.dll", "dbghelp.dll", "symsrv.dll", "mfc71.dll", "mfc80.dll", "patch.dll", "netconfig.dll", "dxtc.dll"];
/// Libraries the games load by name while they run, so no import table mentions them.
const PLUGINS: &[&str] = &["spdx9.dll", "ijl15.dll", "plathook.dll", "dlltie.dll", "w40kmod.dll", "wxpmod.dll"];

/// A C identifier for a module.
fn ident(file: &str) -> String { file.to_lowercase().chars().map(|c| if c.is_ascii_alphanumeric() { c } else { '_' }).collect() }

/// Translates the named programs of one game folder and every library of the game they need.
/// All libraries get addresses of their own, so programs that share them can share the translation.
fn main() -> Result<(), String> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let [folder, out, programs @ ..] = &args[..] else { return Err("usage: recomp <game folder> <output folder> <program>...".into()) };
    if programs.is_empty() { return Err("name at least one program of the game".into()); }
    let mut files: BTreeMap<String, std::path::PathBuf> = BTreeMap::new();
    for e in std::fs::read_dir(folder).map_err(|e| format!("{folder}: {e}"))? {
        let e = e.map_err(|e| e.to_string())?;
        let n = e.file_name().to_string_lossy().to_lowercase();
        if !n.starts_with('.') { files.insert(n, e.path()); }
    }
    let programs: Vec<String> = programs.iter().map(|p| p.to_lowercase()).collect();
    let mut todo: Vec<String> = programs.iter().cloned().chain(PLUGINS.iter().filter(|p| files.contains_key(**p)).map(|p| p.to_string())).collect();
    let mut data: BTreeMap<String, Vec<u8>> = BTreeMap::new();
    while let Some(n) = todo.pop() {
        if data.contains_key(&n) || LEFT_OUT.contains(&n.as_str()) { continue; }
        let Some(p) = files.get(&n) else { if programs.contains(&n) { return Err(format!("{n} is not in {folder}")); } continue };
        let d = std::fs::read(p).map_err(|e| format!("{n}: {e}"))?;
        let img = pe::Image::parse(&d, None).map_err(|e| format!("{n}: {e}"))?;
        todo.extend(img.imports.values().filter_map(|i| i.split('!').next()).map(|d| d.to_lowercase()));
        data.insert(n, d);
    }
    let mut at = 0x0100_0000u32;
    let mut jobs = vec![];
    for (n, d) in data {
        let base = if programs.contains(&n) { None } else {
            let b = at;
            at += (pe::Image::parse(&d, None)?.mem.len() as u32 + 0x1ffff) & !0xffff;
            Some(b)
        };
        jobs.push((n, d, base));
    }
    if at > 0x1000_0000 { return Err("the libraries do not fit below the game's memory".into()); }
    let results: Vec<Result<String, String>> = std::thread::scope(|s| {
        let running: Vec<_> = jobs.iter().map(|(n, d, base)| s.spawn(move || translate(n, d, *base, &std::path::Path::new(out).join("gen").join(ident(n))).map_err(|e| format!("{n}: {e}")))).collect();
        running.into_iter().map(|t| t.join().unwrap_or_else(|_| Err("the translator stopped".into()))).collect()
    });
    for r in results { println!("{}", r?); }
    // Each program is linked with a list of its own modules; the program comes first.
    for p in &programs {
        let used: Vec<&String> = std::iter::once(p).chain(jobs.iter().map(|j| &j.0).filter(|n| !programs.contains(n))).collect();
        let mut c = String::from("#include \"table.h\"\n");
        for n in &used { c += &format!("extern const Module mod_{};\n", ident(n)); }
        c += &format!("const Module *const modules[]={{{}}};\nconst unsigned module_len={};\n", used.iter().map(|n| format!("&mod_{}", ident(n))).collect::<Vec<_>>().join(","), used.len());
        std::fs::write(std::path::Path::new(out).join("gen").join(format!("modules_{}.c", ident(p))), c).map_err(|e| e.to_string())?;
    }
    Ok(())
}

fn translate(file: &str, data: &[u8], rebase: Option<u32>, dir: &std::path::Path) -> Result<String, String> {
    let mut img = pe::Image::parse(data, rebase)?;
    let clr = il::Clr::read(&img)?;
    if let Some(c) = &clr { img.entry = c.entry; }
    let img = img;
    let mut m = Map::default();
    m.functions.insert(img.entry);
    m.functions.extend(img.exports.values().filter(|&&v| img.is_code(v)));
    if let Some(c) = &clr { m.functions.extend(&c.native); }
    let start = m.functions.iter().copied().collect();
    trace(&img, &mut m, start);
    // Pointers stored in data (vtables, callback tables, exception handlers). Each round can expose
    // more function ends, which in turn confirm more unaligned candidates.
    loop {
        let mut roots = vec![];
        // With a relocation table the pointers are known exactly; otherwise every aligned data word is a candidate.
        let slots: Vec<u32> = if img.relocs.is_empty() {
            img.sections.iter().filter(|s| s.name == ".rdata" || s.name == ".data").flat_map(|s| (s.start..s.end.saturating_sub(3)).step_by(4)).collect()
        } else { img.relocs.iter().copied().filter(|&a| !inside(&m, a)).collect() };
        for va in slots {
            let Some(v) = img.u32(va).filter(|&v| img.is_code(v)) else { continue };
            if !m.functions.contains(&v) && !inside(&m, v) && ((!img.relocs.is_empty() && !m.insns.contains_key(&v) && plausible(&img, v)) || (img.relocs.is_empty() && follows_return(&img, v) || after_end(&img, &m, v) || ((prologue(&img, v) || after_table(&img, &m, v)) && !m.insns.contains_key(&v) && !img.imports.contains_key(&va) && plausible(&img, v)) || (in_table(&img, &m, va) && !img.imports.contains_key(&va) && (v % 16 == 0 || (!m.insns.contains_key(&v) && plausible(&img, v)))))) { roots.push(v); }
        }
        let calls = std::mem::take(&mut m.immediates);
        roots.extend(calls.iter().filter(|&&v| !m.functions.contains(&v) && !inside(&m, v)
            && (m.insns.contains_key(&v) || after_end(&img, &m, v) || ((follows_return(&img, v) || prologue(&img, v) || after_table(&img, &m, v)) && !inside(&m, v) && plausible(&img, v)) || img.sections.iter().any(|s| s.exec && s.start == v))));
        m.immediates = calls;
        if !img.relocs.is_empty() { roots.retain(|&v| m.insns.contains_key(&v) || plausible(&img, v)); }
        if roots.is_empty() { break; }
        m.functions.extend(&roots);
        trace(&img, &mut m, roots);
    }

    let catches = exceptions(&img, &mut m);

    let mut gap = 0u64;
    let mut total = 0u64;
    for s in img.sections.iter().filter(|s| s.exec) {
        total += (s.end - s.start) as u64;
        let mut at = s.start;
        for (&ip, &l) in m.insns.range(s.start..s.end).chain(std::iter::once((&s.end, &0))) {
            if ip > at {
                let g = &img.bytes(at)[..(ip - at) as usize];
                if g.iter().all(|&b| b == 0xcc || b == 0x90 || b == 0) {} else { gap += g.len() as u64; if std::env::var_os("RECOMP_DEBUG").is_some() { println!("GAP {file} {at:x} {} {:02x?}", g.len(), &g[..g.len().min(24)]); } }
            }
            at = at.max(ip + l as u32);
        }
    }
    if std::env::var_os("RECOMP_DEBUG").is_some() {
        for &ip in &m.unresolved_jumps {
            let prev: Vec<u32> = m.insns.range(..ip).rev().take(5).map(|(&a, _)| a).collect();
            let show = |a: u32| Decoder::with_ip(32, img.bytes(a), a as u64, DecoderOptions::NONE).decode().to_string();
            println!("JUMP {ip:x} | {} | {}", show(ip), prev.iter().rev().map(|&a| show(a)).collect::<Vec<_>>().join(" ; "));
        }
        for (a, b) in m.insns.iter().zip(m.insns.iter().skip(1)).filter(|((a, l), (b, _))| *a + **l as u32 > **b) { println!("OVERLAP {:x}+{} {:x}", a.0, a.1, b.0); }
        for &v in m.immediates.iter().filter(|&&v| !m.functions.contains(&v) && !m.insns.contains_key(&v)) {
            let prev = m.insns.range(..v).next_back().map(|(&a, &l)| (a, l)).unwrap_or((0, 0));
            println!("CANDIDATE {v:x} inside={} gap={} before={:02x?} code={:02x?}", inside(&m, v), v - prev.0 - prev.1 as u32 * (v >= prev.0 + prev.1 as u32) as u32, &img.bytes(v - 4)[..4], &img.bytes(v)[..8]);
        }
        for a in &m.invalid { println!("INVALID {a:x}"); }
    }
    let shards = (total as usize / 100_000).max(1);
    let funcs: Vec<u32> = m.functions.iter().copied().filter(|f| m.insns.contains_key(f)).collect();
    let (mut full, mut missing) = (0, HashMap::<Mnemonic, usize>::new());
    let mut protos = String::from("#pragma once\n#include \"x86.h\"\n");
    // Call targets that were never decoded still need a symbol to link against.
    for f in &m.functions { protos += &format!("void f_{f:08x}(Cpu*);\n"); }
    let mut parts = vec![String::from("#include \"functions.h\"\n"); shards];
    // Parts are fixed address ranges, so finding a new function only rebuilds the part that holds it.
    let (lo, hi) = (funcs[0] as u64, *funcs.last().unwrap() as u64 + 1);
    for &f in &funcs {
        let (mut c, bad) = lift::function(&img, &m, f);
        // Optimising a function this long takes the compiler many minutes.
        if c.lines().count() > 30000 { c.insert_str(0, "__attribute__((optnone,noinline)) "); }
        if bad.is_empty() { full += 1; }
        for b in bad { *missing.entry(b).or_default() += 1; }
        parts[((f as u64 - lo) * shards as u64 / (hi - lo)) as usize] += &c;
    }
    // The .NET functions join the table under the address of their code.
    let mut listed: BTreeSet<u32> = funcs.iter().copied().collect();
    let managed = clr.as_ref().map_or(0, |c| c.methods.len());
    if let Some(c) = &clr {
        let mut part = String::from("#include \"functions.h\"\n#define PTR(a) ((void*)(c->m+(a)))\n");
        for &a in c.methods.keys() {
            if !listed.insert(a) { return Err(format!("{a:#x} is both native and .NET code")); }
            protos += &format!("void f_{a:08x}(Cpu*);\n");
            part += &c.function(a)?;
        }
        parts.push(part);
    }
    let mut h: Vec<_> = missing.iter().collect();
    h.sort_by(|a, b| b.1.cmp(a.1));
    let report = format!("{file:18} at {:08x}  {:6} functions, {:.2}% translated, {:.1}% of code unexplained, {catches} catch blocks, {managed} .NET functions {}", img.base, funcs.len(), full as f64 * 100.0 / funcs.len() as f64,
        gap as f64 * 100.0 / total as f64, h.iter().take(12).map(|(k, c)| format!("{k:?}:{c}")).collect::<Vec<_>>().join(" "));
    {
        // Leave unchanged files alone so only changed parts are recompiled.
        let write = |n: String, s: &str| {
            let p = dir.join(n);
            if std::fs::read(&p).is_ok_and(|old| old == s.as_bytes()) { return Ok(()); }
            std::fs::write(p, s).map_err(|e| e.to_string())
        };
        std::fs::create_dir_all(dir).map_err(|e| e.to_string())?;
        let mut table = String::from("#include \"functions.h\"\n#include \"table.h\"\n");
        for f in m.functions.iter().filter(|f| !m.insns.contains_key(f)) { table += &format!("void f_{f:08x}(Cpu*c){{unsupported(c,{f:#x}u);}}\n"); }
        let name = ident(file);
        table += "static const Entry table[]={\n";
        for f in &listed { table += &format!("{{{f:#x}u,f_{f:08x}}},\n"); }
        table += "};\nstatic const EhInfo eh_info[]={\n";
        for (h, i) in &m.eh { table += &format!("{{{h:#x}u,{i:#x}u}},\n"); }
        table += "{0}};\nstatic const Symbol imports[]={\n";
        for (slot, name) in &img.imports { table += &format!("{{{slot:#x}u,\"{name}\"}},\n"); }
        table += "{0}};\nstatic const u32 slots[]={\n";
        for (at, to) in clr.iter().flat_map(|c| &c.fixups) { table += &format!("{at:#x}u,{to:#x}u,\n"); }
        table += "0};\nstatic const Symbol exports[]={\n";
        for (name, at) in &img.exports { table += &format!("{{{at:#x}u,\"{name}\"}},\n"); }
        table += &format!("{{0}}}};\nconst Module mod_{name}={{\"{file}\",{:#x}u,{:#x}u,{:#x}u,table,{},eh_info,{},imports,exports,slots}};\n", img.base, img.mem.len(), img.entry, listed.len(), m.eh.len());
        write("functions.h".into(), &protos)?;
        write("table.c".into(), &table)?;
        for (k, p) in parts.iter().enumerate() { write(format!("part{k:03}.c"), p)?; }
    }
    Ok(report)
}
