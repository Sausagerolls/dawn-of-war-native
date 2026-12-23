//! Translates the .NET part of a mixed program. Dawn of War and Winter Assault contain about 190 small Boost
//! thread functions as .NET code, which Windows runs through the .NET framework. Each becomes a C function that
//! is called like any other x86 function. Clean-up code that runs only while an exception passes through is
//! left out: such an exception skips the function, as if it had no local objects.
use crate::pe::Image;
use std::collections::{BTreeMap, BTreeSet};
use std::fmt::Write;

#[derive(Clone, Copy, PartialEq, Debug)]
enum Ty { Void, I4, U1, I1, I2, U2, I8, R4, R8, Struct(u32) }
impl Ty {
    fn size(self) -> u32 { match self { Ty::Void => 0, Ty::I8 | Ty::R8 => 8, Ty::Struct(n) => (n + 3) & !3, _ => 4 } }
}
struct Sig { this: bool, cdecl: bool, ret: Ty, args: Vec<Ty> }

pub struct Clr {
    base: u32,
    mem: Vec<u8>,
    rows: [u32; 64],
    tables: [(u32, u32); 64], // address and row size
    strings: u32,
    blobs: u32,
    wide: [bool; 3],          // strings, guids and blobs have 4-byte indexes
    pub entry: u32,
    /// Slots that Windows fills with the address of a managed function.
    pub fixups: Vec<(u32, u32)>,
    /// Address of each managed function -> its number
    pub methods: BTreeMap<u32, u32>,
    /// Native functions that managed code calls
    pub native: BTreeSet<u32>,
}

impl Clr {
    fn u8(&self, a: u32) -> u32 { self.mem.get(a.wrapping_sub(self.base) as usize).copied().unwrap_or(0) as u32 }
    fn u16(&self, a: u32) -> u32 { self.u8(a) | self.u8(a + 1) << 8 }
    fn u32(&self, a: u32) -> u32 { self.u16(a) | self.u16(a + 2) << 16 }
    fn index(&self, a: u32, wide: bool) -> u32 { if wide { self.u32(a) } else { self.u16(a) } }
    fn row(&self, t: usize, n: u32) -> u32 { self.tables[t].0 + (n - 1) * self.tables[t].1 }
    fn cstr(&self, i: u32) -> String { (self.strings + i..).map(|a| self.u8(a) as u8).take_while(|&b| b != 0).map(|b| b as char).collect() }
    fn blob(&self, i: u32) -> Vec<u8> { let (n, w) = self.number(self.blobs + i); (0..n).map(|k| self.u8(self.blobs + i + w + k) as u8).collect() }
    /// A compressed number and its length.
    fn number(&self, a: u32) -> (u32, u32) {
        let b = self.u8(a);
        if b & 0x80 == 0 { (b, 1) } else if b & 0x40 == 0 { ((b & 0x3f) << 8 | self.u8(a + 1), 2) } else { ((b & 0x1f) << 24 | self.u8(a + 1) << 16 | self.u8(a + 2) << 8 | self.u8(a + 3), 4) }
    }

    /// Returns None for an ordinary program.
    pub fn read(img: &Image) -> Result<Option<Clr>, String> {
        if img.clr == 0 { return Ok(None); }
        let head = img.base + img.clr;
        let mut c = Clr { base: img.base, mem: img.mem.clone(), rows: [0; 64], tables: [(0, 0); 64], strings: 0, blobs: 0, wide: [false; 3], entry: 0, fixups: vec![], methods: BTreeMap::new(), native: BTreeSet::new() };
        let meta = c.base + c.u32(head + 8);
        let mut p = meta + 16 + c.u32(meta + 12);
        let streams = c.u16(p + 2);
        p += 4;
        let mut t = 0;
        for _ in 0..streams {
            let name: String = (p + 8..).map(|a| c.u8(a) as u8).take_while(|&b| b != 0).map(|b| b as char).collect();
            let at = meta + c.u32(p);
            match name.as_str() { "#~" => t = at, "#Strings" => c.strings = at, "#Blob" => c.blobs = at, _ => {} }
            p += 8 + (name.len() as u32 / 4 + 1) * 4;
        }
        if t == 0 { return Err("the .NET part has no table of functions".into()); }
        for k in 0..3 { c.wide[k] = c.u8(t + 6) >> k & 1 == 1; }
        let valid = c.u32(t + 8) as u64 | (c.u32(t + 12) as u64) << 32;
        let mut p = t + 24;
        for k in 0..64 { if valid >> k & 1 == 1 { c.rows[k] = c.u32(p); p += 4; } }
        let rows = c.rows;
        let (s, g, b) = (if c.wide[0] { 4 } else { 2 }, if c.wide[1] { 4 } else { 2 }, if c.wide[2] { 4 } else { 2 });
        let ix = |t: usize| if rows[t] > 0xffff { 4 } else { 2 };
        let coded = |bits: u32, ts: &[usize]| if ts.iter().any(|&t| rows[t] >= 1 << (16 - bits)) { 4 } else { 2 };
        for k in 0..64 {
            if rows[k] == 0 { continue; }
            let size = match k {
                0 => 2 + s + 3 * g, 1 => coded(2, &[0, 0x1a, 0x23, 1]) + 2 * s, 2 => 4 + 2 * s + coded(2, &[2, 1, 0x1b]) + ix(4) + ix(6), 4 => 2 + s + b, 6 => 8 + s + b + ix(8), 8 => 4 + s,
                0xa => coded(3, &[2, 1, 0x1a, 6, 0x1b]) + s + b, 0xc => coded(5, &[6, 4, 1, 2, 8, 9, 0xa, 0, 0xe, 0x17, 0x14, 0x11, 0x1a, 0x1b, 0x20, 0x23, 0x26, 0x27, 0x28]) + coded(3, &[6, 0xa]) + b,
                0xd => coded(1, &[4, 8]) + b, 0xe => 2 + coded(2, &[2, 6, 0x20]) + b, 0xf => 6 + ix(2), 0x11 => b, 0x1d => 4 + ix(4), 0x20 | 0x23 | 0x29 => break, _ => return Err(format!("unknown .NET table {k:#x}")),
            };
            c.tables[k] = (p, size);
            p += rows[k] * size;
        }
        for n in 1..=rows[6] {
            let r = c.row(6, n);
            if c.u32(r) == 0 { continue; }
            let at = c.base + c.u32(r);
            if c.u16(r + 4) & 3 == 0 { c.methods.insert(at, n); } else { c.native.insert(at); }
        }
        let main = c.u32(head + 20);
        if main >> 24 != 6 || c.u16(c.row(6, main & 0xffffff) + 4) & 3 == 0 { return Err("the .NET part has an unexpected starting point".into()); }
        c.entry = c.base + c.u32(c.row(6, main & 0xffffff));
        let (list, len) = (c.base + c.u32(head + 48), c.u32(head + 52));
        for k in 0..len / 8 {
            let (at, n) = (c.base + c.u32(list + 8 * k), c.u16(list + 8 * k + 4));
            if c.u16(list + 8 * k + 6) & 3 != 1 { return Err("unknown kind of .NET function slot".into()); }
            for j in 0..n { let m = c.u32(at + 4 * j); c.fixups.push((at + 4 * j, c.base + c.u32(c.row(6, m & 0xffffff)))); }
        }
        Ok(Some(c))
    }

    fn name(&self, token: u32) -> String {
        let r = self.row((token >> 24) as usize, token & 0xffffff);
        let s = |a| self.index(a, self.wide[0]);
        match token >> 24 { 2 => self.cstr(s(r + 4)), 1 => self.cstr(s(r + self.tables[1].1 - 2 * if self.wide[0] { 4 } else { 2 })), _ => String::new() }
    }
    fn struct_size(&self, token: u32) -> Result<u32, String> {
        (1..=self.rows[0xf]).map(|n| self.row(0xf, n)).find(|&r| token >> 24 == 2 && self.index(r + 6, self.rows[2] > 0xffff) == token & 0xffffff).map(|r| self.u32(r + 2)).ok_or(format!("no size for type {token:#x}"))
    }
    /// Reads one type; the text collects names of calling conventions on the way.
    fn ty(&self, s: &[u8], i: &mut usize, notes: &mut String) -> Result<Ty, String> {
        let b = s.get(*i).copied().ok_or("short signature")?;
        *i += 1;
        let coded = |i: &mut usize| { // a type reference, compressed
            let v = s[*i] as u32;
            let (d, n) = if v & 0x80 == 0 { (v, 1) } else if v & 0x40 == 0 { ((v & 0x3f) << 8 | s[*i + 1] as u32, 2) } else { ((v & 0x1f) << 24 | (s[*i + 1] as u32) << 16 | (s[*i + 2] as u32) << 8 | s[*i + 3] as u32, 4) };
            *i += n;
            [2u32, 1, 0x1b, 0][d as usize & 3] << 24 | d >> 2
        };
        Ok(match b {
            1 => Ty::Void, 2 | 5 => Ty::U1, 4 => Ty::I1, 6 => Ty::I2, 3 | 7 => Ty::U2, 8 | 9 | 0x18 | 0x19 => Ty::I4, 0xa | 0xb => Ty::I8, 0xc => Ty::R4, 0xd => Ty::R8, 0x1c => Ty::I4,
            0xf | 0x10 | 0x45 => { let t = self.ty(s, i, &mut String::new())?; if b == 0x45 { t } else { Ty::I4 } }
            0x11 => Ty::Struct(self.struct_size(coded(i))?),
            0x12 => { coded(i); Ty::I4 }
            0x1b => { self.sig(s, i)?; Ty::I4 }
            0x1f | 0x20 => { *notes += &self.name(coded(i)); self.ty(s, i, notes)? }
            _ => return Err(format!("unknown type {b:#x}")),
        })
    }
    fn sig(&self, s: &[u8], i: &mut usize) -> Result<Sig, String> {
        let kind = s[*i];
        let n = s[*i + 1];
        *i += 2;
        let mut notes = String::new();
        let ret = self.ty(s, i, &mut notes)?;
        let args = (0..n).map(|_| self.ty(s, i, &mut String::new())).collect::<Result<_, _>>()?;
        Ok(Sig { this: notes.contains("Thiscall") || kind & 15 == 3, cdecl: notes.contains("Cdecl") || kind & 15 == 1, ret, args })
    }
    fn method_sig(&self, n: u32) -> Result<Sig, String> { self.sig(&self.blob(self.index(self.row(6, n) + 8 + if self.wide[0] { 4 } else { 2 }, self.wide[2])), &mut 0) }

    /// C code that calls `target`, taking its arguments from the evaluation stack.
    fn call(&self, sig: &Sig, stack: &mut Vec<Ty>, target: &str, back: u32) -> Result<String, String> {
        let first = stack.len().checked_sub(sig.args.len()).ok_or("empty stack")?;
        let (mut s, mut bytes) = (String::from("{"), 0);
        for k in (0..sig.args.len()).rev() {
            let (d, t) = (first + k, sig.args[k]);
            if k == 0 && sig.this { write!(s, "c->r[1]=i{d};").unwrap(); continue; }
            bytes += t.size();
            match t {
                Ty::I8 => write!(s, "c->r[4]-=8;W64(c,c->r[4],l{d});"),
                Ty::Struct(n) => write!(s, "c->r[4]-={0};memcpy(PTR(c->r[4]),v{d},{n});", t.size()),
                Ty::R4 | Ty::R8 => return Err("floating point argument".into()),
                _ => write!(s, "push(c,i{d});"),
            }.unwrap();
        }
        write!(s, "push(c,{back:#x}u);{target}").unwrap();
        if sig.cdecl { write!(s, "c->r[4]+={bytes};").unwrap(); }
        stack.truncate(first);
        match sig.ret {
            Ty::Void => {}
            Ty::I8 => write!(s, "l{first}=(u64)c->r[2]<<32|c->r[0];").unwrap(),
            Ty::Struct(n) if n <= 4 => write!(s, "v{first}[0]=c->r[0];").unwrap(),
            Ty::U1 => write!(s, "i{first}=(u8)c->r[0];").unwrap(),
            Ty::I1 => write!(s, "i{first}=(int8_t)c->r[0];").unwrap(),
            Ty::I2 => write!(s, "i{first}=(int16_t)c->r[0];").unwrap(),
            Ty::U2 => write!(s, "i{first}=(u16)c->r[0];").unwrap(),
            Ty::I4 => write!(s, "i{first}=c->r[0];").unwrap(),
            _ => return Err("unsupported result type".into()),
        }
        if sig.ret != Ty::Void { stack.push(match sig.ret { Ty::I8 | Ty::Struct(_) => sig.ret, _ => Ty::I4 }); }
        Ok(s + "}")
    }

    /// Translates the managed function at `at`.
    pub fn function(&self, at: u32) -> Result<String, String> {
        self.body(at).map_err(|e| format!(".NET function {at:#x}: {e}"))
    }
    fn body(&self, at: u32) -> Result<String, String> {
        let sig = self.method_sig(self.methods[&at])?;
        let h = self.u8(at);
        let (code, len, vars) = if h & 3 == 2 { (at + 1, h >> 2, 0) } else { (at + 12, self.u32(at + 4), self.u32(at + 8) & 0xffffff) };
        let mut locals = vec![];
        if vars != 0 {
            let s = self.blob(self.index(self.row(0x11, vars), self.wide[2]));
            let mut i = 2;
            for _ in 0..s[1] { locals.push(self.ty(&s, &mut i, &mut String::new())?); }
        }
        // Frame, from the bottom: local variables, then `this`. Arguments lie above the return address.
        let mut size = 0;
        let place: Vec<u32> = locals.iter().map(|t| { let p = size; size += t.size(); p }).collect();
        let this = size;
        if sig.this { size += 4; }
        let mut up = size + 4;
        let args: Vec<u32> = sig.args.iter().enumerate().map(|(k, t)| if k == 0 && sig.this { this } else { let p = up; up += t.size(); p }).collect();
        let bytes = up - size - 4;
        // Clean-up blocks that the normal path enters would need more work; none of the games has one.
        if h & 11 == 11 {
            let e = (code + len + 3) & !3;
            let big = self.u8(e) & 0x40 != 0;
            let n = if big { (self.u32(e) >> 8) / 24 } else { self.u8(e + 1) / 12 };
            for k in 0..n { let kind = if big { self.u32(e + 4 + 24 * k) } else { self.u16(e + 4 + 12 * k) }; if !matches!(kind, 0 | 1 | 2 | 4) { return Err("unknown exception block".into()); } }
        }
        let mut lines: BTreeMap<u32, String> = BTreeMap::new();
        let mut targets = BTreeSet::new();
        let mut slots: BTreeSet<(usize, u8, u32)> = BTreeSet::new();
        let mut work = vec![(0u32, Vec::<Ty>::new())];
        while let Some((mut p, mut st)) = work.pop() {
            loop {
                if lines.contains_key(&p) { targets.insert(p); lines.entry(p).and_modify(|_| {}); break; }
                if p >= len { return Err("runs past its end".into()); }
                let start = p;
                let mut op = self.u8(code + p);
                p += 1;
                if op == 0xfe { op = 0xfe00 | self.u8(code + p); p += 1; }
                let a = code + p;
                let mut s = String::new();
                let d = st.len();
                let load = |t: Ty, at: String, d: usize| -> Result<(String, Ty), String> { Ok(match t {
                    Ty::I4 => (format!("i{d}=R32(c,{at});"), Ty::I4), Ty::U1 => (format!("i{d}=R8(c,{at});"), Ty::I4), Ty::I1 => (format!("i{d}=(int8_t)R8(c,{at});"), Ty::I4),
                    Ty::U2 => (format!("i{d}=R16(c,{at});"), Ty::I4), Ty::I2 => (format!("i{d}=(int16_t)R16(c,{at});"), Ty::I4), Ty::I8 => (format!("l{d}=R64(c,{at});"), Ty::I8),
                    Ty::Struct(n) => (format!("memcpy(v{d},PTR({at}),{n});"), t), _ => return Err("unsupported variable type".into()) }) };
                let mut jump: Option<(u32, bool)> = None; // target, and whether the next instruction can follow
                macro_rules! pop { ($t:pat) => { match st.pop() { Some($t) => st.len(), o => return Err(format!("operand {o:?} at {start:#x}")) } } }
                macro_rules! push { ($t:expr) => { st.push($t) } }
                let signed8 = |v: u32| v as u8 as i8 as i32;
                match op {
                    0x02..=0x05 | 0x0e => { let k = if op == 0x0e { p += 1; self.u8(a) } else { op - 2 } as usize; let (c, t) = load(*sig.args.get(k).ok_or("no such argument")?, format!("fp+{}", args[k]), d)?; s = c; push!(t); }
                    0x06..=0x09 | 0x11 => { let k = if op == 0x11 { p += 1; self.u8(a) } else { op - 6 } as usize; let (c, t) = load(*locals.get(k).ok_or("no such local")?, format!("fp+{}", place[k]), d)?; s = c; push!(t); }
                    0x0a..=0x0d | 0x13 => {
                        let k = if op == 0x13 { p += 1; self.u8(a) } else { op - 10 } as usize;
                        let to = place[k];
                        s = match locals[k] { Ty::I8 => format!("W64(c,fp+{to},l{});", pop!(Ty::I8)), Ty::Struct(n) => format!("memcpy(PTR(fp+{to}),v{},{n});", pop!(Ty::Struct(_))), Ty::U1 | Ty::I1 => format!("W8(c,fp+{to},i{});", pop!(Ty::I4)), Ty::I4 => format!("W32(c,fp+{to},i{});", pop!(Ty::I4)), _ => return Err("unsupported local".into()) };
                    }
                    0x0f => { p += 1; s = format!("i{d}=fp+{};", args[self.u8(a) as usize]); push!(Ty::I4); }
                    0x12 => { p += 1; s = format!("i{d}=fp+{};", place[self.u8(a) as usize]); push!(Ty::I4); }
                    0x15..=0x1e => { s = format!("i{d}={}u;", (op as i32 - 0x16) as u32); push!(Ty::I4); }
                    0x1f => { p += 1; s = format!("i{d}={}u;", signed8(self.u8(a)) as u32); push!(Ty::I4); }
                    0x20 => { p += 4; s = format!("i{d}={}u;", self.u32(a)); push!(Ty::I4); }
                    0x21 => { p += 8; s = format!("l{d}={:#x}ull;", self.u32(a) as u64 | (self.u32(a + 4) as u64) << 32); push!(Ty::I8); }
                    0x26 => { st.pop().ok_or("empty stack")?; }
                    0x28 => {
                        p += 4;
                        let t = self.u32(a);
                        if t >> 24 != 6 { return Err(format!("calls {t:#x} outside the program at {start:#x}")); }
                        let callee = self.base + self.u32(self.row(6, t & 0xffffff));
                        s = self.call(&self.method_sig(t & 0xffffff)?, &mut st, &format!("f_{callee:08x}(c);"), code + p)?;
                    }
                    0x29 => {
                        p += 4;
                        let sg = self.sig(&self.blob(self.index(self.row(0x11, self.u32(a) & 0xffffff), self.wide[2])), &mut 0)?;
                        let f = pop!(Ty::I4);
                        s = self.call(&sg, &mut st, &format!("dispatch(c,i{f});"), code + p)?;
                    }
                    0x2a => {
                        match sig.ret { Ty::Void => {}, Ty::I8 => { let k = pop!(Ty::I8); s = format!("c->r[0]=(u32)l{k};c->r[2]=l{k}>>32;"); } Ty::Struct(n) if n <= 4 => s = format!("c->r[0]=v{}[0];", pop!(Ty::Struct(_))), _ => s = format!("c->r[0]=i{};", pop!(Ty::I4)) }
                        write!(s, "c->r[4]=fp+{};return;", size + 4 + if sig.cdecl { 0 } else { bytes }).unwrap();
                        slots.extend(st.iter().enumerate().map(|(k, t)| slot(k, *t)));
                        lines.insert(start, s);
                        break;
                    }
                    0x2b | 0x38 | 0xde | 0xdd => { let o = if matches!(op, 0x2b | 0xde) { p += 1; signed8(self.u8(a)) } else { p += 4; self.u32(a) as i32 }; if op >= 0xdd { st.clear(); } jump = Some((p.wrapping_add(o as u32), false)); }
                    0x2c..=0x37 | 0x39..=0x44 => {
                        let (k, o) = if op < 0x38 { p += 1; (op - 0x2c, signed8(self.u8(a))) } else { p += 4; (op - 0x39, self.u32(a) as i32) };
                        let test = if k < 2 { let v = pop!(Ty::I4); format!("{}i{v}", if k == 0 { "!" } else { "" }) } else {
                            let wide = st.last() == Some(&Ty::I8);
                            let (y, x) = if wide { (pop!(Ty::I8), pop!(Ty::I8)) } else { (pop!(Ty::I4), pop!(Ty::I4)) };
                            let sign = [2, 3, 4, 5, 6].contains(&k);
                            let (v, cast) = (if wide { "l" } else { "i" }, match (sign, wide) { (false, _) => "", (true, true) => "(int64_t)", _ => "(int32_t)" });
                            format!("{cast}{v}{x}{}{cast}{v}{y}", ["==", ">=", ">", "<=", "<", "!=", ">=", ">", "<=", "<"][k as usize - 2])
                        };
                        jump = Some((p.wrapping_add(o as u32), true));
                        s = format!("if({test})");
                    }
                    0x46..=0x4a | 0x4c => { let k = pop!(Ty::I4); let (c, t) = load(match op { 0x46 => Ty::I1, 0x47 => Ty::U1, 0x48 => Ty::I2, 0x49 => Ty::U2, 0x4a => Ty::I4, _ => Ty::I8 }, format!("i{k}"), k)?; s = c; push!(t); }
                    0x52..=0x54 => { let v = pop!(Ty::I4); let k = pop!(Ty::I4); s = format!("W{}(c,i{k},i{v});", 8 << (op - 0x52)); }
                    0x55 => { let v = pop!(Ty::I8); let k = pop!(Ty::I4); s = format!("W64(c,i{k},l{v});"); }
                    0x58..=0x5c | 0x5f..=0x61 | 0xfe01..=0xfe05 => {
                        let wide = st.last() == Some(&Ty::I8);
                        let (y, x) = if wide { (pop!(Ty::I8), pop!(Ty::I8)) } else { (pop!(Ty::I4), pop!(Ty::I4)) };
                        let (v, n) = if wide { ("l", "int64_t") } else { ("i", "int32_t") };
                        let test = op >= 0xfe00;
                        let (o, sign) = match op { 0x58 => ("+", false), 0x59 => ("-", false), 0x5a => ("*", false), 0x5b => ("/", true), 0x5c => ("/", false), 0x5f => ("&", false), 0x60 => ("|", false), 0x61 => ("^", false), 0xfe01 => ("==", false), 0xfe02 => (">", true), 0xfe03 => (">", false), 0xfe04 => ("<", true), _ => ("<", false) };
                        let cast = if sign { format!("({n})") } else { String::new() };
                        s = format!("{}{x}={cast}{v}{x}{o}{cast}{v}{y};", if test { "i" } else { v });
                        push!(if wide && !test { Ty::I8 } else { Ty::I4 });
                    }
                    0x62..=0x64 => { let y = pop!(Ty::I4); let x = pop!(Ty::I4); s = format!("i{x}={}i{x}{}(i{y}&31);", if op == 0x63 { "(int32_t)" } else { "" }, if op == 0x62 { "<<" } else { ">>" }); push!(Ty::I4); }
                    0x69 | 0x6d => { if st.last() == Some(&Ty::I8) { let k = pop!(Ty::I8); s = format!("i{k}=(u32)l{k};"); push!(Ty::I4); } }
                    0x6a => { let k = pop!(Ty::I4); s = format!("l{k}=(int64_t)(int32_t)i{k};"); push!(Ty::I8); }
                    0x71 => { p += 4; let n = self.struct_size(self.u32(a))?; let k = pop!(Ty::I4); s = format!("memcpy(v{k},PTR(i{k}),{n});"); push!(Ty::Struct(n)); }
                    0x7e | 0x7f => {
                        p += 4;
                        let f = self.u32(a) & 0xffffff;
                        let wide = self.rows[4] > 0xffff;
                        let at = self.base + (1..=self.rows[0x1d]).map(|n| self.row(0x1d, n)).find(|&r| self.index(r + 4, wide) == f).map(|r| self.u32(r)).ok_or("variable without an address")?;
                        s = if op == 0x7e { format!("i{d}=R32(c,{at:#x}u);") } else { format!("i{d}={at:#x}u;") };
                        push!(Ty::I4);
                    }
                    0xfe0f => { let k = pop!(Ty::I4); s = format!("c->r[4]-=(i{k}+3)&~3u;i{k}=c->r[4];"); push!(Ty::I4); }
                    0xfe12 => { p += 1; }
                    0xfe13 | 0x00 => {}
                    0xfe17 => { let n = pop!(Ty::I4); let y = pop!(Ty::I4); let x = pop!(Ty::I4); s = format!("memcpy(PTR(i{x}),PTR(i{y}),i{n});"); }
                    0xfe18 => { let n = pop!(Ty::I4); let y = pop!(Ty::I4); let x = pop!(Ty::I4); s = format!("memset(PTR(i{x}),i{y},i{n});"); }
                    _ => return Err(format!("unknown instruction {op:#x} at {start:#x}")),
                }
                slots.extend(st.iter().enumerate().map(|(k, t)| slot(k, *t)));
                if let Some((t, both)) = jump {
                    write!(s, "goto L{t};").unwrap();
                    targets.insert(t);
                    work.push((t, st.clone()));
                    if !both { lines.insert(start, s); break; }
                }
                // The next instruction may already be done, or lie elsewhere in the output.
                write!(s, "goto L{p};").unwrap();
                targets.insert(p);
                lines.insert(start, s);
            }
        }
        let mut out = format!("void f_{at:08x}(Cpu*c){{");
        if sig.this { out += "push(c,c->r[1]);"; }
        write!(out, "c->r[4]-={};const u32 fp=c->r[4];", size - if sig.this { 4 } else { 0 }).unwrap();
        for (k, kind, n) in &slots { match kind { 0 => write!(out, "u32 i{k}=0;"), 1 => write!(out, "u64 l{k}=0;"), _ => write!(out, "u32 v{k}[{n}]={{0}};") }.unwrap(); }
        // `this` was pushed first, so it lies above the local variables.
        out.push('\n');
        for (k, s) in &lines { if targets.contains(k) { write!(out, "L{k}:;").unwrap(); } out += s; out.push('\n'); }
        Ok(out + "}\n")
    }
}

/// The C variable that holds a stack position: structures of one position share the largest size needed here.
fn slot(k: usize, t: Ty) -> (usize, u8, u32) { match t { Ty::I8 => (k, 1, 0), Ty::Struct(_) => (k, 2, 16), _ => (k, 0, 0) } }
