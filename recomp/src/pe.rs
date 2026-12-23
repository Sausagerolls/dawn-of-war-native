//! Minimal PE32 loader: maps sections into a flat image and lists imports.
use std::collections::{BTreeMap, BTreeSet};

pub struct Section { pub name: String, pub start: u32, pub end: u32, pub exec: bool }

pub struct Image {
    pub base: u32,
    pub entry: u32,
    pub mem: Vec<u8>,
    pub sections: Vec<Section>,
    /// Import address table slot -> "dll!name"
    pub imports: BTreeMap<u32, String>,
    pub exports: BTreeMap<String, u32>,
    /// Every address holding a pointer that the loader would adjust. Empty for fixed programs.
    pub relocs: BTreeSet<u32>,
    /// Offset of the .NET header, 0 for ordinary programs
    pub clr: u32,
}

impl Image {
    pub fn parse(d: &[u8], rebase: Option<u32>) -> Result<Image, String> {
        let u16f = |o: usize| d.get(o..o + 2).map(|b| u16::from_le_bytes([b[0], b[1]])).ok_or("truncated file");
        let u32f = |o: usize| d.get(o..o + 4).map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]])).ok_or("truncated file");
        if d.get(..2) != Some(b"MZ") { return Err("not a Windows program".into()); }
        let pe = u32f(60)? as usize;
        if d.get(pe..pe + 4) != Some(b"PE\0\0") || u16f(pe + 4)? != 0x14c { return Err("not a 32-bit x86 program".into()); }
        let count = u16f(pe + 6)? as usize;
        let opt = pe + 24;
        if u16f(opt)? != 0x10b { return Err("not PE32".into()); }
        let old = u32f(opt + 28)?;
        let base = rebase.unwrap_or(old);
        let size = u32f(opt + 56)? as usize;
        if size > 256 << 20 { return Err("image is implausibly large".into()); }
        let mut mem = vec![0u8; size];
        let mut sections = vec![];
        let table = opt + u16f(pe + 20)? as usize;
        for i in 0..count {
            let q = table + 40 * i;
            let name = String::from_utf8_lossy(d.get(q..q + 8).ok_or("truncated file")?).trim_end_matches('\0').to_string();
            let (vs, va, rs, ro) = (u32f(q + 8)?, u32f(q + 12)?, u32f(q + 16)?, u32f(q + 20)?);
            let n = rs.min(vs.max(1)) as usize;
            let src = d.get(ro as usize..ro as usize + n).ok_or("section outside file")?;
            mem.get_mut(va as usize..va as usize + n).ok_or("section outside image")?.copy_from_slice(src);
            sections.push(Section { name, start: base + va, end: base + va + vs, exec: u32f(q + 36)? & 0x2000_0000 != 0 });
        }
        let mut img = Image { base, entry: base + u32f(opt + 16)?, mem, sections, imports: BTreeMap::new(), exports: BTreeMap::new(), relocs: BTreeSet::new(), clr: u32f(opt + 208)? };
        img.relocate(u32f(opt + 136)?, u32f(opt + 140)?, base.wrapping_sub(old));
        if base != old && img.relocs.is_empty() { return Err("this program cannot be moved to another address".into()); }
        img.read_exports(u32f(opt + 96)?);
        let mut q = base + u32f(opt + 104)?;
        while let Some(name) = img.u32(q + 12).filter(|&n| n != 0) {
            let dll = img.cstr(base + name);
            let iat = base + img.u32(q + 16).ok_or("bad imports")?;
            let look = match img.u32(q) { Some(0) | None => iat, Some(v) => base + v };
            for k in 0.. {
                let Some(e) = img.u32(look + 4 * k).filter(|&e| e != 0) else { break };
                let sym = if e >> 31 == 1 { format!("#{}", e & 0xffff) } else { img.cstr(base + e + 2) };
                img.imports.insert(iat + 4 * k, format!("{dll}!{sym}"));
            }
            q += 20;
        }
        Ok(img)
    }
    fn relocate(&mut self, dir: u32, size: u32, delta: u32) {
        let (mut q, end) = (self.base + dir, self.base + dir + size);
        while dir != 0 && q + 8 <= end {
            let (Some(page), Some(len)) = (self.u32(q), self.u32(q + 4)) else { break };
            if len < 8 { break; }
            for k in 0..(len - 8) / 2 {
                let Some(e) = self.bytes(q + 8 + 2 * k).get(..2).map(|b| u16::from_le_bytes([b[0], b[1]])) else { break };
                if e >> 12 != 3 { continue; }
                let at = self.base + page + (e & 0xfff) as u32;
                let Some(v) = self.u32(at) else { continue };
                let o = (at - self.base) as usize;
                self.mem[o..o + 4].copy_from_slice(&v.wrapping_add(delta).to_le_bytes());
                self.relocs.insert(at);
            }
            q += len;
        }
    }
    fn read_exports(&mut self, dir: u32) {
        if dir == 0 { return; }
        let e = self.base + dir;
        let g = |a: u32| self.u32(a).unwrap_or(0);
        let mut out = BTreeMap::new();
        for i in 0..g(e + 24) {
            let ord = self.bytes(self.base + g(e + 36) + 2 * i).get(..2).map_or(0, |b| u16::from_le_bytes([b[0], b[1]]) as u32);
            out.insert(self.cstr(self.base + g(self.base + g(e + 32) + 4 * i)), self.base + g(self.base + g(e + 28) + 4 * ord));
        }
        // Some libraries are imported by number.
        for k in 0..g(e + 20) { let a = g(self.base + g(e + 28) + 4 * k); if a != 0 { out.insert(format!("#{}", g(e + 16) + k), self.base + a); } }
        self.exports = out;
    }
    pub fn bytes(&self, va: u32) -> &[u8] { self.mem.get(va.wrapping_sub(self.base) as usize..).unwrap_or(&[]) }
    pub fn u32(&self, va: u32) -> Option<u32> { self.bytes(va).get(..4).map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]])) }
    fn cstr(&self, va: u32) -> String { String::from_utf8_lossy(self.bytes(va).split(|&b| b == 0).next().unwrap_or(&[])).into() }
    pub fn is_code(&self, va: u32) -> bool { self.sections.iter().any(|s| s.exec && va >= s.start && va < s.end) }
}
