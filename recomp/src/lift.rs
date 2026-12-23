//! Stage 2: turn one guest function into C. Unknown instructions become `unsupported` traps.
use crate::{jump_table, pe::Image, Map};
use iced_x86::*;
use std::collections::BTreeSet;
use std::fmt::Write;

fn ea(i: &Instruction) -> String {
    let mut s = format!("{:#x}u", i.memory_displacement32());
    if i.memory_base() != Register::None { write!(s, "+c->r[{}]", i.memory_base().number()).unwrap(); }
    if i.memory_index() != Register::None { write!(s, "+c->r[{}]*{}u", i.memory_index().number(), i.memory_index_scale()).unwrap(); }
    if i.segment_prefix() == Register::FS { s += "+c->fs"; }
    s
}
fn bits(i: &Instruction, k: u32) -> usize {
    match i.op_kind(k) { OpKind::Register => i.op_register(k).size() * 8, OpKind::Memory => i.memory_size().size() * 8, _ if k == 0 => 32, _ => bits(i, 0) }
}
fn get(i: &Instruction, k: u32) -> Option<String> {
    Some(match i.op_kind(k) {
        OpKind::Register => { let r = i.op_register(k); let n = r.number(); match (r.is_gpr(), r.size()) {
            (true, 4) => format!("c->r[{n}]"), (true, 2) => format!("(u16)c->r[{n}]"),
            (true, 1) if n < 4 => format!("(u8)c->r[{n}]"), (true, 1) => format!("(u8)(c->r[{}]>>8)", n - 4), _ => return None } }
        OpKind::Memory => match bits(i, k) { b @ (8 | 16 | 32) => format!("R{b}(c,{})", ea(i)), _ => return None },
        OpKind::Immediate8 | OpKind::Immediate16 | OpKind::Immediate32 | OpKind::Immediate8to16 | OpKind::Immediate8to32 => format!("{:#x}u", i.immediate(k) as u32),
        _ => return None,
    })
}
fn put(i: &Instruction, k: u32, v: &str) -> Option<String> {
    Some(match i.op_kind(k) {
        OpKind::Register => { let r = i.op_register(k); let n = r.number(); match (r.is_gpr(), r.size()) {
            (true, 4) => format!("c->r[{n}]={v};"), (true, 2) => format!("c->r[{n}]=(c->r[{n}]&0xffff0000u)|(u16)({v});"),
            (true, 1) if n < 4 => format!("c->r[{n}]=(c->r[{n}]&0xffffff00u)|(u8)({v});"),
            (true, 1) => format!("c->r[{0}]=(c->r[{0}]&0xffff00ffu)|(u32)(u8)({v})<<8;", n - 4), _ => return None } }
        OpKind::Memory => match bits(i, k) { b @ (8 | 16 | 32) => format!("W{b}(c,{},{v});", ea(i)), _ => return None },
        _ => return None,
    })
}
fn cond(cc: ConditionCode) -> Option<&'static str> {
    use ConditionCode::*;
    Some(match cc { o => "c->of", no => "!c->of", b => "c->cf", ae => "!c->cf", e => "c->zf", ne => "!c->zf", be => "(c->cf|c->zf)", a => "!(c->cf|c->zf)",
        s => "c->sf", ns => "!c->sf", p => "c->pf", np => "!c->pf", l => "(c->sf!=c->of)", ge => "(c->sf==c->of)", le => "(c->zf|(c->sf!=c->of))", g => "!(c->zf|(c->sf!=c->of))", _ => return Option::None })
}
/// Scalar float source: xmm lane 0 or memory.
fn ss(i: &Instruction, k: u32) -> Option<String> {
    Some(match i.op_kind(k) { OpKind::Register if i.op_register(k).is_xmm() => format!("c->x[{}].f[0]", i.op_register(k).number()), OpKind::Memory => format!("RF32(c,{})", ea(i)), _ => return None })
}
fn xmm(i: &Instruction, k: u32) -> Option<String> {
    Some(match i.op_kind(k) { OpKind::Register if i.op_register(k).is_xmm() => format!("c->x[{}]", i.op_register(k).number()), OpKind::Memory if bits(i, k) == 128 => format!("R128(c,{})", ea(i)), _ => return None })
}
/// Scalar double source.
fn sd(i: &Instruction, k: u32) -> Option<String> {
    Some(match i.op_kind(k) { OpKind::Register if i.op_register(k).is_xmm() => format!("c->x[{}].d[0]", i.op_register(k).number()), OpKind::Memory => format!("RF64(c,{})", ea(i)), _ => return None })
}
/// x87 source operand.
fn fp(i: &Instruction, k: u32) -> Option<String> {
    Some(match i.op_kind(k) {
        OpKind::Register => format!("ST({})", i.op_register(k).number()),
        OpKind::Memory => match i.memory_size() { MemorySize::Float32 => format!("(double)RF32(c,{})", ea(i)), MemorySize::Float64 => format!("RF64(c,{})", ea(i)),
            MemorySize::Int32 => format!("(double)(s32)R32(c,{})", ea(i)), MemorySize::Int16 => format!("(double)(s16)R16(c,{})", ea(i)), MemorySize::Int64 => format!("(double)(s64)R64(c,{})", ea(i)), _ => return None },
        _ => return None,
    })
}

/// Packed operand (MMX, SSE, memory or shift count) widened to `Xmm`.
fn packed(i: &Instruction, k: u32) -> Option<String> {
    Some(match i.op_kind(k) {
        OpKind::Register if i.op_register(k).is_mm() => format!("(Xmm){{.q={{c->mm[{}]}}}}", i.op_register(k).number()),
        OpKind::Register if i.op_register(k).is_gpr32() => format!("(Xmm){{.u={{c->r[{}]}}}}", i.op_register(k).number()),
        OpKind::Memory if bits(i, k) == 64 => format!("(Xmm){{.q={{R64(c,{})}}}}", ea(i)),
        OpKind::Memory if bits(i, k) == 32 => format!("(Xmm){{.u={{R32(c,{})}}}}", ea(i)),
        OpKind::Immediate8 => format!("(Xmm){{.q={{{}}}}}", i.immediate8()),
        _ => return xmm(i, k),
    })
}
fn string_op(i: &Instruction, backwards: bool) -> Option<String> {
    use Mnemonic::*;
    let size = match i.mnemonic() { Movsb | Stosb | Cmpsb | Scasb | Lodsb => 1, Movsw | Stosw | Cmpsw | Scasw | Lodsw => 2, _ => 4 };
    let b = size * 8;
    // Only libraries that ever set the direction flag pay for checking it.
    let n = if backwards { format!("(c->df?-{size}:{size})") } else { size.to_string() };
    let step = match i.mnemonic() {
        Movsb | Movsw | Movsd => format!("W{b}(c,c->r[7],R{b}(c,c->r[6]));c->r[6]+={n};c->r[7]+={n};"),
        Stosb | Stosw | Stosd => format!("W{b}(c,c->r[7],c->r[0]);c->r[7]+={n};"),
        Cmpsb | Cmpsw | Cmpsd => format!("sub(c,R{b}(c,c->r[6]),R{b}(c,c->r[7]),{b});c->r[6]+={n};c->r[7]+={n};"),
        Scasb | Scasw | Scasd => format!("sub(c,c->r[0],R{b}(c,c->r[7]),{b});c->r[7]+={n};"),
        Lodsb => format!("c->r[0]=(c->r[0]&0xffffff00u)|R8(c,c->r[6]);c->r[6]+={n};"), Lodsw => format!("c->r[0]=(c->r[0]&0xffff0000u)|R16(c,c->r[6]);c->r[6]+={n};"), Lodsd => format!("c->r[0]=R32(c,c->r[6]);c->r[6]+={n};"),
        _ => return None,
    };
    let stop = match (i.mnemonic(), i.has_repne_prefix()) { (Cmpsb | Cmpsw | Cmpsd | Scasb | Scasw | Scasd, true) => "if(c->zf)break;", (Cmpsb | Cmpsw | Cmpsd | Scasb | Scasw | Scasd, _) => "if(!c->zf)break;", _ => "" };
    Some(if i.has_rep_prefix() || i.has_repne_prefix() { format!("while(c->r[1]){{{step}c->r[1]--;{stop}}}") } else { step })
}
fn locked(i: &Instruction) -> Option<String> {
    use Mnemonic::*;
    if i.op_kind(0) != OpKind::Memory { return None; }
    // Bit tests with a constant index; an index in a register could reach other words.
    if matches!(i.mnemonic(), Bts | Btr | Btc) {
        if i.op_kind(1) != OpKind::Immediate8 { return None; }
        let n = i.immediate8() & 31;
        let (f, m) = match i.mnemonic() { Bts => ("or", 1u32 << n), Btr => ("and", !(1u32 << n)), _ => ("xor", 1u32 << n) };
        return Some(format!("{{u32 o=__atomic_fetch_{f}((u32*)(c->m+{}),{m:#x}u,__ATOMIC_SEQ_CST);c->cf=o>>{n}&1;}}", ea(i)));
    }
    if i.mnemonic() == Cmpxchg8b { return Some(format!("cas8(c,{});", ea(i))); }
    if bits(i, 0) != 32 { return None; }
    let (f, v) = match i.mnemonic() { Add | Xadd => ("add", get(i, 1)?), Sub => ("sub", get(i, 1)?), And => ("and", get(i, 1)?), Or => ("or", get(i, 1)?), Inc => ("add", "1".into()), Dec => ("sub", "1".into()),
        Xchg => return Some(format!("{{u32 v=__atomic_exchange_n(ATOM({}),{},__ATOMIC_SEQ_CST);{}}}", ea(i), get(i, 1)?, put(i, 1, "v")?)),
        Cmpxchg => return Some(format!("cas(c,{},{});", ea(i), get(i, 1)?)), _ => return None };
    let fl = match i.mnemonic() { Add | Xadd => "add(c,o,v,32);", Sub => "sub(c,o,v,32);", And => "logic(c,o&v,32);", Or => "logic(c,o|v,32);", Inc => "inc(c,o,32);", _ => "dec(c,o,32);" };
    let back = if i.mnemonic() == Xadd { put(i, 1, "o")? } else { String::new() };
    Some(format!("{{u32 v={v},o=__atomic_fetch_{f}(ATOM({}),v,__ATOMIC_SEQ_CST);{fl}{back}}}", ea(i)))
}

fn body(i: &Instruction, backwards: bool) -> Option<String> {
    use Mnemonic::*;
    if i.is_string_instruction() { return string_op(i, backwards); }
    if i.has_lock_prefix() || (i.mnemonic() == Xchg && i.op_kind(0) == OpKind::Memory) { return locked(i); }
    if i.has_rep_prefix() || i.has_repne_prefix() { if !matches!(i.mnemonic(), Movss | Addss | Mulss | Subss | Divss | Sqrtss | Cvttss2si | Cvtss2si | Cvtsi2ss | Rsqrtss | Cmpss | Movsd | Cvttsd2si | Cvtsd2si | Addsd | Subsd | Mulsd | Divsd | Sqrtsd | Cvtsd2ss | Cvtss2sd | Cvtsi2sd | Cmpsd | Maxss | Minss | Maxsd | Minsd | Rcpss | Pshuflw | Pshufhw | Cvttps2dq | Cvtdq2pd | Movdqu | Movq | Movdq2q | Movq2dq | Lddqu | Ret | Nop | Pause) { return None; } }
    let b = if i.op_count() > 0 { bits(i, 0) } else { 32 };
    let m = i.mnemonic();
    Some(match m {
        Nop | Pause | Prefetchnta | Prefetcht0 | Emms | Wait => String::new(),
        Mov if i.op_kind(1) != OpKind::Register || i.op_register(1).is_gpr() => put(i, 0, &get(i, 1)?)?,
        Lea => put(i, 0, &ea(i))?,
        Movzx => put(i, 0, &get(i, 1)?)?,
        Movsx => put(i, 0, &format!("(u32)(s32)(s{})({})", bits(i, 1), get(i, 1)?))?,
        Push if b == 32 => format!("{{u32 v={};push(c,v);}}", get(i, 0)?),
        Pop if b == 32 => format!("{{u32 v=pop(c);{}}}", put(i, 0, "v")?),
        Leave => "c->r[4]=c->r[5];c->r[5]=pop(c);".into(),
        Add | Sub | Adc | Sbb => { let e = match m { Add => "add(c,A,D,B)", Sub => "sub(c,A,D,B)", Adc => "adc(c,A,D,c->cf,B)", _ => "sbb(c,A,D,c->cf,B)" };
            put(i, 0, "v").map(|w| format!("{{u32 v={};{w}}}", e.replace('A', "a_").replace('D', "d_").replace('B', &b.to_string())))
                .and_then(|s| Some(format!("{{u32 a_={},d_={};{s}}}", get(i, 0)?, get(i, 1)?)))? }
        Cmp => format!("sub(c,{},{},{b});", get(i, 0)?, get(i, 1)?),
        Test => format!("logic(c,({})&({}),{b});", get(i, 0)?, get(i, 1)?),
        And | Or | Xor => { let o = match m { And => "&", Or => "|", _ => "^" }; format!("{{u32 v=logic(c,({}){o}({}),{b});{}}}", get(i, 0)?, get(i, 1)?, put(i, 0, "v")?) }
        Not => put(i, 0, &format!("~({})", get(i, 0)?))?,
        Neg => format!("{{u32 v=sub(c,0,{},{b});{}}}", get(i, 0)?, put(i, 0, "v")?),
        Inc | Dec => format!("{{u32 v={}(c,{},{b});{}}}", if m == Inc { "inc" } else { "dec" }, get(i, 0)?, put(i, 0, "v")?),
        Shl | Shr | Sar | Rol | Ror => format!("{{u32 v={}(c,{},{},{b});{}}}", match m { Shl => "shl", Shr => "shr", Rol => "rol", Ror => "ror", _ => "sar" }, get(i, 0)?, get(i, 1)?, put(i, 0, "v")?),
        Imul if i.op_count() == 1 && b == 32 => format!("{{s64 t=(s64)(s32)c->r[0]*(s32){};c->r[0]=(u32)t;c->r[2]=(u32)(t>>32);c->cf=c->of=t!=(s32)t;}}", get(i, 0)?),
        Imul if i.op_count() >= 2 && b >= 16 => { let (x, y) = if i.op_count() == 3 { (1, 2) } else { (0, 1) }; format!("{{u32 v=imul(c,{},{},{b});{}}}", get(i, x)?, get(i, y)?, put(i, 0, "v")?) }
        Imul if i.op_count() == 1 && b == 8 => format!("{{s32 t=(s8)c->r[0]*(s8){};c->r[0]=(c->r[0]&0xffff0000u)|(u16)t;c->cf=c->of=t!=(s8)t;}}", get(i, 0)?),
        Mul if b == 8 => format!("{{u32 t=(u8)c->r[0]*(u32){};c->r[0]=(c->r[0]&0xffff0000u)|t;c->cf=c->of=t>255;}}", get(i, 0)?),
        Mul if b == 32 => format!("{{u64 t=(u64)c->r[0]*{};c->r[0]=(u32)t;c->r[2]=(u32)(t>>32);c->cf=c->of=c->r[2]!=0;}}", get(i, 0)?),
        Div if b == 32 => format!("{{u64 n=(u64)c->r[2]<<32|c->r[0];u32 d={};if(!d||n/d>>32)unsupported(c,{:#x}u);c->r[0]=(u32)(n/d);c->r[2]=(u32)(n%d);}}", get(i, 0)?, i.ip32()),
        Idiv if b == 32 => format!("{{s64 n=(s64)((u64)c->r[2]<<32|c->r[0]);s64 d=(s32){};if(!d||(d==-1&&n==INT64_MIN)||n/d!=(s32)(n/d))unsupported(c,{:#x}u);c->r[0]=(u32)(n/d);c->r[2]=(u32)(n%d);}}", get(i, 0)?, i.ip32()),
        Cdq => "c->r[2]=(u32)((s32)c->r[0]>>31);".into(),
        Cwde => "c->r[0]=(u32)(s32)(s16)c->r[0];".into(),
        Xchg if i.op_kind(0) == OpKind::Register => format!("{{u32 p={},q={};{}{}}}", get(i, 0)?, get(i, 1)?, put(i, 1, "p")?, put(i, 0, "q")?),
        Lahf => "c->r[0]=(c->r[0]&0xffff00ffu)|(c->sf<<7|c->zf<<6|c->pf<<2|2|c->cf)<<8;".into(),
        _ if format!("{m:?}").starts_with("Set") => put(i, 0, cond(i.condition_code())?)?,
        _ if format!("{m:?}").starts_with("Cmov") => format!("if({}){{{}}}", cond(i.condition_code())?, put(i, 0, &get(i, 1)?)?),
        // SSE
        Movss => match (i.op_kind(0), i.op_kind(1)) {
            (OpKind::Register, OpKind::Memory) => format!("{{Xmm t={{{{0}}}};t.f[0]={};c->x[{}]=t;}}", ss(i, 1)?, i.op0_register().number()),
            (OpKind::Register, _) => format!("{}={};", ss(i, 0)?, ss(i, 1)?), _ => format!("WF32(c,{},{});", ea(i), ss(i, 1)?) },
        Addss | Subss | Mulss | Divss => format!("{0}={0}{1}{2};", ss(i, 0)?, match m { Addss => "+", Subss => "-", Mulss => "*", _ => "/" }, ss(i, 1)?),
        Sqrtss => format!("{}=sqrtf({});", ss(i, 0)?, ss(i, 1)?),
        Comiss | Ucomiss => format!("fcmp(c,{},{});", ss(i, 0)?, ss(i, 1)?),
        Cvtsi2ss => format!("{}=(float)(s32){};", ss(i, 0)?, get(i, 1)?),
        Cvttss2si => put(i, 0, &format!("cvtt({})", ss(i, 1)?))?,
        Cvtss2si => put(i, 0, &format!("cvtr({})", ss(i, 1)?))?,
        Movaps | Movups | Movapd | Movupd | Movntps | Movntdq | Movdqa | Movdqu => if i.op_kind(0) == OpKind::Memory { format!("W128(c,{},{});", ea(i), xmm(i, 1)?) } else { format!("{}={};", xmm(i, 0)?, xmm(i, 1)?) },
        Addps | Subps | Mulps | Divps => format!("{{Xmm s={1};for(int k=0;k<4;k++){0}.f[k]{2}=s.f[k];}}", xmm(i, 0)?, xmm(i, 1)?, match m { Addps => "+", Subps => "-", Mulps => "*", _ => "/" }),
        Xorps | Andps | Orps | Xorpd | Andpd | Orpd => format!("{{Xmm s={1};for(int k=0;k<4;k++){0}.u[k]{2}=s.u[k];}}", xmm(i, 0)?, xmm(i, 1)?, match m { Xorps | Xorpd => "^", Andps | Andpd => "&", _ => "|" }),
        Andnps | Andnpd => format!("{{Xmm s={1};for(int k=0;k<4;k++){0}.u[k]=~{0}.u[k]&s.u[k];}}", xmm(i, 0)?, xmm(i, 1)?),
        Maxps | Minps => format!("{{Xmm s={1};for(int k=0;k<4;k++){0}.f[k]={0}.f[k]{2}s.f[k]?{0}.f[k]:s.f[k];}}", xmm(i, 0)?, xmm(i, 1)?, if m == Maxps { ">" } else { "<" }),
        Shufps => { let n = i.immediate8() as u32; format!("{{Xmm a={0},s={1};{0}.u[0]=a.u[{2}];{0}.u[1]=a.u[{3}];{0}.u[2]=s.u[{4}];{0}.u[3]=s.u[{5}];}}", xmm(i, 0)?, xmm(i, 1)?, n & 3, n >> 2 & 3, n >> 4 & 3, n >> 6 & 3) }
        Sqrtps | Rsqrtps | Rcpps => format!("{{Xmm s={1};for(int k=0;k<4;k++){0}.f[k]={2};}}", xmm(i, 0)?, xmm(i, 1)?, match m { Sqrtps => "sqrtf(s.f[k])", Rsqrtps => "1.0f/sqrtf(s.f[k])", _ => "1.0f/s.f[k]" }),
        Rsqrtss => format!("{}=1.0f/sqrtf({});", ss(i, 0)?, ss(i, 1)?),
        Cmpps => format!("{{Xmm s={1};for(int k=0;k<4;k++){0}.u[k]=fcc({0}.f[k],s.f[k],{2});}}", xmm(i, 0)?, xmm(i, 1)?, i.immediate8()),
        Cmpss => format!("c->x[{}].u[0]=fcc({},{},{});", i.op0_register().number(), ss(i, 0)?, ss(i, 1)?, i.immediate8()),
        Unpcklps | Unpckhps => { let (p, q) = if m == Unpcklps { (0, 1) } else { (2, 3) }; format!("{{Xmm a={0},s={1};{0}.u[0]=a.u[{p}];{0}.u[1]=s.u[{p}];{0}.u[2]=a.u[{q}];{0}.u[3]=s.u[{q}];}}", xmm(i, 0)?, xmm(i, 1)?) }
        Movlhps => format!("{}.q[1]={}.q[0];", xmm(i, 0)?, xmm(i, 1)?),
        Movhlps => format!("{}.q[0]={}.q[1];", xmm(i, 0)?, xmm(i, 1)?),
        Movlps | Movhps => { let h = (m == Movhps) as u32; if i.op_kind(0) == OpKind::Memory { format!("W64(c,{},{}.q[{h}]);", ea(i), xmm(i, 1)?) } else { format!("{}.q[{h}]=R64(c,{});", xmm(i, 0)?, ea(i)) } }
        Movmskps => put(i, 0, &format!("({0}.u[0]>>31|{0}.u[1]>>31<<1|{0}.u[2]>>31<<2|{0}.u[3]>>31<<3)", xmm(i, 1)?))?,
        Movsd => match (i.op_kind(0), i.op_kind(1)) { (OpKind::Memory, _) => format!("W64(c,{},{}.q[0]);", ea(i), xmm(i, 1)?), (_, OpKind::Memory) => format!("{}=(Xmm){{.q={{R64(c,{})}}}};", xmm(i, 0)?, ea(i)), _ => format!("{}.q[0]={}.q[0];", xmm(i, 0)?, xmm(i, 1)?) },
        Cvttsd2si if i.op_kind(1) == OpKind::Memory => put(i, 0, &format!("cvtt(RF64(c,{}))", ea(i)))?,
        Cvttsd2si if i.op_kind(1) == OpKind::Register => put(i, 0, &format!("cvtt({}.d[0])", xmm(i, 1)?))?,
        Cvtpi2ps => format!("{{Xmm s={1};{0}.f[0]=(float)s.s[0];{0}.f[1]=(float)s.s[1];}}", xmm(i, 0)?, packed(i, 1)?),
        Cvtps2pi => format!("{{Xmm s={1};c->mm[{0}]=(u64)cvtr(s.f[1])<<32|cvtr(s.f[0]);}}", i.op0_register().number(), packed(i, 1)?),
        Movd | Movq | Movntq | Movdq2q => { let n = if m == Movd { 32 } else { 64 }; let f = if m == Movd { "u" } else { "q" }; let s = packed(i, 1)?; match i.op_kind(0) {
            OpKind::Memory => format!("{{Xmm s={s};W{n}(c,{},s.{f}[0]);}}", ea(i)), _ => { let r = i.op0_register(); let k = r.number();
                if r.is_mm() { format!("{{Xmm s={s};c->mm[{k}]=s.{f}[0];}}") } else if r.is_xmm() { format!("{{Xmm s={s};c->x[{k}]=(Xmm){{.q={{s.{f}[0]}}}};}}") } else { format!("{{Xmm s={s};c->r[{k}]=s.u[0];}}") } } } }
        Paddsw | Psubsw | Paddw | Psubw | Paddd | Psubd | Pmulhw | Pmullw | Pand | Por | Pxor | Psraw | Psrad | Psrld | Pslld | Psrlq | Psrldq | Packuswb | Packsswb | Packssdw | Paddb | Psubb | Pandn | Paddusb | Psubusb | Paddusw | Psubusw | Pcmpeqb | Pcmpeqw | Pcmpeqd | Pcmpgtb | Pcmpgtw | Pcmpgtd | Pmaddwd | Pmulhuw | Pmuludq | Psllw | Psrlw | Psllq | Paddq | Pslldq | Pminub | Pmaxub | Pminsw | Pmaxsw | Pavgb | Pavgw | Psadbw | Paddsb
        | Punpcklbw | Punpckhbw | Punpcklwd | Punpckhwd | Punpckldq | Punpckhdq | Punpcklqdq | Punpckhqdq => {
            let r = i.op0_register(); let k = r.number(); let f = format!("{m:?}").to_lowercase(); let (a, d) = (packed(i, 0)?, packed(i, 1)?);
            if r.is_mm() { format!("c->mm[{k}]={f}({a},{d},8).q[0];") } else { format!("c->x[{k}]={f}({a},{d},16);") } }
        Addsd | Subsd | Mulsd | Divsd => format!("{0}={0}{1}{2};", sd(i, 0)?, match m { Addsd => "+", Subsd => "-", Mulsd => "*", _ => "/" }, sd(i, 1)?),
        Sqrtsd => format!("{}=sqrt({});", sd(i, 0)?, sd(i, 1)?),
        Comisd | Ucomisd => format!("fcmp(c,{},{});", sd(i, 0)?, sd(i, 1)?),
        Cmpsd => format!("c->x[{0}].q[0]=dcc({1},{2},{3})?~0ull:0;", i.op0_register().number(), sd(i, 0)?, sd(i, 1)?, i.immediate8()),
        Maxss | Minss => format!("{{float a={0},s={1};{0}=a{2}s?a:s;}}", ss(i, 0)?, ss(i, 1)?, if m == Maxss { ">" } else { "<" }),
        Maxsd | Minsd => format!("{{double a={0},s={1};{0}=a{2}s?a:s;}}", sd(i, 0)?, sd(i, 1)?, if m == Maxsd { ">" } else { "<" }),
        Rcpss => format!("{}=1.0f/{};", ss(i, 0)?, ss(i, 1)?),
        Cvtsi2sd => format!("{}=(double)(s32){};", sd(i, 0)?, get(i, 1)?),
        Cvtss2sd => format!("{}=(double){};", sd(i, 0)?, ss(i, 1)?),
        Cvtsd2ss => format!("{}=(float){};", ss(i, 0)?, sd(i, 1)?),
        Cvtsd2si => put(i, 0, &format!("cvtr({})", sd(i, 1)?))?,
        Movlpd | Movhpd => { let h = (m == Movhpd) as u32; if i.op_kind(0) == OpKind::Memory { format!("W64(c,{},{}.q[{h}]);", ea(i), xmm(i, 1)?) } else { format!("{}.q[{h}]=R64(c,{});", xmm(i, 0)?, ea(i)) } }
        Addpd | Subpd | Mulpd | Divpd => format!("{{Xmm s={1};for(int k=0;k<2;k++){0}.d[k]{2}=s.d[k];}}", xmm(i, 0)?, xmm(i, 1)?, match m { Addpd => "+", Subpd => "-", Mulpd => "*", _ => "/" }),
        Unpcklpd | Unpckhpd => { let h = (m == Unpckhpd) as u32; format!("{{Xmm s={1};{0}.q[0]={0}.q[{h}];{0}.q[1]=s.q[{h}];}}", xmm(i, 0)?, xmm(i, 1)?) }
        Shufpd => { let n = i.immediate8() as u32; format!("{{Xmm a={0},s={1};{0}.q[0]=a.q[{2}];{0}.q[1]=s.q[{3}];}}", xmm(i, 0)?, xmm(i, 1)?, n & 1, n >> 1 & 1) }
        Pshufd => { let n = i.immediate8() as u32; format!("{{Xmm s={1};{0}.u[0]=s.u[{2}];{0}.u[1]=s.u[{3}];{0}.u[2]=s.u[{4}];{0}.u[3]=s.u[{5}];}}", xmm(i, 0)?, xmm(i, 1)?, n & 3, n >> 2 & 3, n >> 4 & 3, n >> 6 & 3) }
        Pshufw => { let n = i.immediate8() as u32; format!("{{Xmm s={},v={{{{0}}}};for(int k=0;k<4;k++)v.w[k]=s.w[{n}>>(2*k)&3];c->mm[{}]=v.q[0];}}", packed(i, 1)?, i.op0_register().number()) }
        Cvttps2dq | Cvtps2dq => format!("{{Xmm s={1};for(int k=0;k<4;k++){0}.u[k]={2}(s.f[k]);}}", xmm(i, 0)?, xmm(i, 1)?, if m == Cvttps2dq { "cvtt" } else { "cvtr" }),
        Cvtdq2ps => format!("{{Xmm s={1};for(int k=0;k<4;k++){0}.f[k]=(float)s.s[k];}}", xmm(i, 0)?, xmm(i, 1)?),
        Sfence | Mfence | Lfence => "__atomic_thread_fence(__ATOMIC_SEQ_CST);".into(),
        Std => "c->df=1;".into(), Cld => "c->df=0;".into(),
        // Rare integer
        Bsf if b == 32 => format!("{{u32 v={};c->zf=!v;if(v){}}}", get(i, 1)?, put(i, 0, "__builtin_ctz(v)")?),
        Bt if b == 32 && i.op_kind(0) == OpKind::Register => format!("c->cf={}>>({}&31)&1;", get(i, 0)?, get(i, 1)?),
        Bts | Btr | Btc if b == 32 && (i.op_kind(0) == OpKind::Register || i.op_kind(1) == OpKind::Immediate8) => {
            let e = match i.mnemonic() { Bts => "o|m", Btr => "o&~m", _ => "o^m" };
            format!("{{u32 o={},n=({})&31,m=1u<<n;c->cf=o>>n&1;{}}}", get(i, 0)?, get(i, 1)?, put(i, 0, e)?)
        }
        Pushad => "{u32 sp=c->r[4];for(int k=0;k<8;k++)push(c,k==4?sp:c->r[k]);}".into(),
        Popad => "for(int k=7;k>=0;k--){u32 v=pop(c);if(k!=4)c->r[k]=v;}".into(),
        Cmpxchg if b == 32 => format!("{{u32 d={},a=c->r[0];sub(c,a,d,32);if(a==d){{{}}}else c->r[0]=d;}}", get(i, 0)?, put(i, 0, &get(i, 1)?)?),
        Rcr if b == 32 => format!("{{u32 v=rcr(c,{},{});{}}}", get(i, 0)?, get(i, 1)?, put(i, 0, "v")?),
        Shld | Shrd if b == 32 => format!("{{u32 v={}(c,{},{},{});{}}}", if m == Shld { "shld" } else { "shrd" }, get(i, 0)?, get(i, 1)?, get(i, 2)?, put(i, 0, "v")?),
        // With a register as the bit number, a memory operand is a bit string that can start anywhere.
        Bt | Bts | Btr | Btc if b == 32 && (i.op0_kind() == OpKind::Register || i.op0_kind() == OpKind::Memory) => {
            let n = get(i, 1)?;
            let (read, write): (String, Box<dyn Fn(&str) -> String>) = if i.op0_kind() == OpKind::Memory {
                let at = if i.op_kind(1) == OpKind::Register { format!("({})+4*(u32)((s32)({n})>>5)", ea(i)) } else { ea(i) };
                (format!("u32 a_={at},n_=({n})&31,v_=R32(c,a_);"), Box::new(|v| format!("W32(c,a_,{v});")))
            } else { let r = get(i, 0)?; (format!("u32 n_=({n})&31,v_={r};"), Box::new(move |v| format!("{r}={v};"))) };
            let change = match i.mnemonic() { Bts => write("v_|1u<<n_"), Btr => write("v_&~(1u<<n_)"), Btc => write("v_^1u<<n_"), _ => String::new() };
            format!("{{{read}c->cf=v_>>n_&1;{change}}}")
        }
        Bswap => put(i, 0, &format!("__builtin_bswap32({})", get(i, 0)?))?,
        Bsr if b == 32 => format!("{{u32 v={};c->zf=!v;if(v){}}}", get(i, 1)?, put(i, 0, "31-__builtin_clz(v)")?),
        Xadd if b == 32 => format!("{{u32 p={},q={};u32 v=add(c,p,q,32);{}{}}}", get(i, 0)?, get(i, 1)?, put(i, 1, "p")?, put(i, 0, "v")?),
        Cpuid => "cpuid(c);".into(),
        Rdtsc => "{u64 t=guest_tsc();c->r[0]=(u32)t;c->r[2]=(u32)(t>>32);}".into(),
        Pushfd => "push(c,flags(c));".into(), Popfd => "setflags(c,pop(c));".into(),
        // Segment registers hold fixed values, as Windows sets them. They are only ever saved for a crash report.
        Mov if i.op1_register().is_segment_register() => put(i, 0, match i.op1_register() { Register::CS => "0x1b", Register::FS => "0x3b", Register::GS => "0", _ => "0x23" })?,
        Sahf => "{u32 f=c->r[0]>>8;c->cf=f&1;c->pf=f>>2&1;c->zf=f>>6&1;c->sf=f>>7&1;}".into(),
        Stmxcsr => format!("W32(c,{},0x1f80u);", ea(i)), Ldmxcsr => String::new(),   // rounding stays at nearest
        Clc => "c->cf=0;".into(), Stc => "c->cf=1;".into(), Cmc => "c->cf=!c->cf;".into(),
        Pextrw => { let k = if i.op1_register().is_mm() { 3 } else { 7 }; put(i, 0, &format!("({}).w[{}]", packed(i, 1)?, i.immediate8() & k))? }
        Pinsrw => { let r = i.op0_register(); let v = if i.op_kind(1) == OpKind::Memory { format!("R16(c,{})", ea(i)) } else { format!("(u16)c->r[{}]", i.op1_register().number()) };
            let n = i.immediate8() as u32; if r.is_mm() { format!("{{Xmm t={};t.w[{}]={v};c->mm[{}]=t.q[0];}}", packed(i, 0)?, n & 3, r.number()) } else { format!("c->x[{}].w[{}]={v};", r.number(), n & 7) } }
        Pmovmskb => { let n = if i.op1_register().is_mm() { 8 } else { 16 }; format!("{{Xmm s={};u32 v=0;for(int k=0;k<{n};k++)v|=(u32)(s.b[k]>>7)<<k;c->r[{}]=v;}}", packed(i, 1)?, i.op0_register().number()) }
        Pshuflw | Pshufhw => { let (n, h) = (i.immediate8() as u32, if m == Pshufhw { 4 } else { 0 }); format!("{{Xmm s={1},v=s;for(int k=0;k<4;k++)v.w[{h}+k]=s.w[{h}+({n}>>(2*k)&3)];{0}=v;}}", xmm(i, 0)?, xmm(i, 1)?) }
        Movmskpd => put(i, 0, &format!("(u32)({0}.q[0]>>63|{0}.q[1]>>63<<1)", xmm(i, 1)?))?,
        Movq2dq => format!("c->x[{}]=(Xmm){{.q={{c->mm[{}]}}}};", i.op0_register().number(), i.op1_register().number()),
        Lddqu => format!("{}={};", xmm(i, 0)?, xmm(i, 1)?),
        Cmppd => format!("{{Xmm s={1};for(int k=0;k<2;k++){0}.q[k]=dcc({0}.d[k],s.d[k],{2})?~0ull:0;}}", xmm(i, 0)?, xmm(i, 1)?, i.immediate8()),
        Cvtdq2pd => format!("{{Xmm s={1};{0}.d[0]=s.s[0];{0}.d[1]=s.s[1];}}", xmm(i, 0)?, packed(i, 1)?),
        Cvtps2pd => format!("{{Xmm s={1};{0}.d[0]=s.f[0];{0}.d[1]=s.f[1];}}", xmm(i, 0)?, packed(i, 1)?),
        Cvtpd2ps => format!("{{Xmm s={1};{0}=(Xmm){{{{0}}}};{0}.f[0]=(float)s.d[0];{0}.f[1]=(float)s.d[1];}}", xmm(i, 0)?, xmm(i, 1)?),
        Cvttps2pi => format!("{{Xmm s={1};c->mm[{0}]=(u64)cvtt(s.f[1])<<32|cvtt(s.f[0]);}}", i.op0_register().number(), packed(i, 1)?),
        Rcl if b == 32 => format!("{{u32 v={};for(u32 n=({})&31;n;n--){{u32 k=v>>31;v=v<<1|c->cf;c->cf=k;}}{}}}", get(i, 0)?, get(i, 1)?, put(i, 0, "v")?),
        Fprem1 => "ST(0)=remainder(ST(0),ST(1));c->fcc=0;".into(), Fninit => "c->top=0;c->fcw=0x37f;c->fcc=0;".into(),
        Xlatb => "c->r[0]=(c->r[0]&0xffffff00u)|R8(c,c->r[3]+(u8)c->r[0]);".into(),
        // x87
        Fldln2 => "fpush(c,0x1.62e42fefa39efp-1);".into(), Fldl2e => "fpush(c,0x1.71547652b82fep+0);".into(), Fldlg2 => "fpush(c,0x1.34413509f79ffp-2);".into(), Fldpi => "fpush(c,0x1.921fb54442d18p+1);".into(),
        Fsincos => "{double v=ST(0);if(TRIG(v)){ST(0)=sin(v);fpush(c,cos(v));}}".into(), Fptan => "if(TRIG(ST(0))){ST(0)=tan(ST(0));fpush(c,1.0);}".into(),
        Fpatan => "{double x=fpop(c);ST(0)=atan2(ST(0),x);}".into(), Fyl2x => "{double x=fpop(c);ST(0)=ST(0)*log2(x);}".into(),
        F2xm1 => "ST(0)=expm1(ST(0)*0x1.62e42fefa39efp-1);".into(), Fscale => "{double e=trunc(ST(1));ST(0)=ldexp(ST(0),e>4096?4096:e<-4096?-4096:(int)e);}".into(),
        Fcom | Fcomp | Fucom | Fucomp | Ficom | Ficomp => { let v = if i.op_count() == 2 { fp(i, 1)? } else { fp(i, 0)? }; let s = format!("fcom(c,ST(0),{v});"); if matches!(m, Fcomp | Fucomp | Ficomp) { s + "fpop(c);" } else { s } }
        Fcompp | Fucompp => "fcom(c,ST(0),ST(1));fpop(c);fpop(c);".into(),
        Ftst => "fcom(c,ST(0),0.0);".into(),
        Fnstsw => put(i, 0, "(c->fcc|c->top<<11)")?,
        Fldl2t => "fpush(c,0x1.a934f0979a371p+1);".into(),
        Fxam => "{double v=ST(0);c->fcc=(signbit(v)?0x200:0)|(isnan(v)?0x100:isinf(v)?0x500:v==0?0x4000:0x400);}".into(),
        Fincstp => "c->top=(c->top+1)&7;".into(), Fdecstp => "c->top=(c->top-1)&7;".into(), Ffree => String::new(),
        Fyl2xp1 => "{double x=fpop(c);ST(0)=ST(0)*(log1p(x)*0x1.71547652b82fep+0);}".into(),
        Fprem => "ST(0)=fmod(ST(0),ST(1));c->fcc=0;".into(),
        Frndint => "ST(0)=fround(c,ST(0));".into(), Fnclex => String::new(),
        Fld if i.memory_size() == MemorySize::Float80 => format!("fpush(c,ld80(c,{}));", ea(i)),
        Fld | Fild => format!("{{double v={};fpush(c,v);}}", fp(i, 0)?),
        Fldz => "fpush(c,0.0);".into(), Fld1 => "fpush(c,1.0);".into(),
        Fst | Fstp => { let s = match (i.op_kind(0), i.memory_size()) { (OpKind::Register, _) => format!("ST({})=ST(0);", i.op0_register().number()),
            (_, MemorySize::Float32) => format!("WF32(c,{},(float)ST(0));", ea(i)), (_, MemorySize::Float64) => format!("WF64(c,{},ST(0));", ea(i)), (_, MemorySize::Float80) => format!("st80(c,{},ST(0));", ea(i)), _ => return None };
            if m == Fstp { s + "fpop(c);" } else { s } }
        Fisttp => format!("{{double v=trunc(fpop(c));{}}}", match i.memory_size() { MemorySize::Int32 => format!("W32(c,{},cvtt(v));", ea(i)), MemorySize::Int16 => format!("W16(c,{},v>=-32768&&v<=32767?(u16)(s16)v:0x8000);", ea(i)),
            _ => format!("W64(c,{},v>=-0x1p63&&v<0x1p63?(u64)(s64)v:1ull<<63);", ea(i)) }),
        Fistp | Fist => { let s = match i.memory_size() { MemorySize::Int32 => format!("W32(c,{},cvtt(fround(c,ST(0))));", ea(i)),
            MemorySize::Int16 => format!("{{double v=fround(c,ST(0));W16(c,{},v>=-32768&&v<=32767?(u16)(s16)v:0x8000);}}", ea(i)),
            MemorySize::Int64 => format!("{{double v=fround(c,ST(0));W64(c,{},v>=-0x1p63&&v<0x1p63?(u64)(s64)v:1ull<<63);}}", ea(i)), _ => return None }; if m == Fistp { s + "fpop(c);" } else { s } }
        Fldcw => format!("c->fcw=R16(c,{});", ea(i)), Fnstcw => format!("W16(c,{},c->fcw);", ea(i)),
        Fchs => "ST(0)=-ST(0);".into(), Fabs => "ST(0)=fabs(ST(0));".into(), Fsqrt => "ST(0)=sqrt(ST(0));".into(), Fsin => "if(TRIG(ST(0)))ST(0)=sin(ST(0));".into(), Fcos => "if(TRIG(ST(0)))ST(0)=cos(ST(0));".into(),
        Fxch => format!("{{double v=ST(0);ST(0)=ST({0});ST({0})=v;}}", i.op_register(i.op_count() - 1).number()),
        Fadd | Fmul | Fsub | Fsubr | Fdiv | Fdivr | Fiadd | Fimul | Fisub | Fisubr | Fidiv | Fidivr | Faddp | Fmulp | Fsubp | Fsubrp | Fdivp | Fdivrp => {
            let (d, s) = if i.op_count() == 2 { (fp(i, 0)?, fp(i, 1)?) } else { ("ST(0)".into(), fp(i, 0)?) };
            let (o, rev) = match m { Fadd | Fiadd | Faddp => ("+", false), Fmul | Fimul | Fmulp => ("*", false), Fsub | Fisub | Fsubp => ("-", false), Fsubr | Fisubr | Fsubrp => ("-", true), Fdiv | Fidiv | Fdivp => ("/", false), _ => ("/", true) };
            let e = if rev { format!("{d}={s}{o}{d};") } else { format!("{d}={d}{o}{s};") };
            if matches!(m, Faddp | Fmulp | Fsubp | Fsubrp | Fdivp | Fdivrp) { e + "fpop(c);" } else { e } }
        Fcomi | Fucomi | Fcomip | Fucomip => { let s = format!("fcmp(c,ST(0),ST({}));", i.op_register(1).number()); if matches!(m, Fcomip | Fucomip) { s + "fpop(c);" } else { s } }
        _ => return None,
    })
}

/// True if this call reaches `_setjmp3`, directly or through an import stub.
fn calls_setjmp(img: &Image, i: &Instruction) -> bool {
    let slot = |i: &Instruction| (i.op0_kind() == OpKind::Memory && i.memory_base() == Register::None && i.memory_index() == Register::None).then(|| i.memory_displacement32());
    let at = match i.flow_control() {
        FlowControl::IndirectCall => slot(i),
        FlowControl::Call => { let t = i.near_branch32(); let j = Decoder::with_ip(32, img.bytes(t), t as u64, DecoderOptions::NONE).decode(); if j.flow_control() == FlowControl::IndirectBranch { slot(&j) } else { None } }
        _ => None,
    };
    at.and_then(|a| img.imports.get(&a)).is_some_and(|n| n.ends_with("!_setjmp3"))
}

/// Returns C source and the mnemonics that could not be translated.
pub fn function(img: &Image, m: &Map, start: u32) -> (String, Vec<Mnemonic>) {
    let (mut seen, mut leaders, mut work) = (BTreeSet::new(), BTreeSet::from([start]), vec![start]);
    let decode = |ip: u32| Decoder::with_ip(32, img.bytes(ip), ip as u64, DecoderOptions::NONE).decode();
    let outside = |t: u32| t != start && m.functions.contains(&t);
    while let Some(ip) = work.pop() {
        if outside(ip) || !m.insns.contains_key(&ip) || !seen.insert(ip) { continue; }
        let i = decode(ip);
        let mut go = |t: u32| { leaders.insert(t); work.push(t) };
        match i.flow_control() {
            FlowControl::ConditionalBranch => { go(i.near_branch32()); go(i.next_ip32()) }
            FlowControl::UnconditionalBranch => go(i.near_branch32()),
            FlowControl::IndirectBranch => jump_table(img, &i).into_iter().for_each(go),
            FlowControl::Return | FlowControl::Interrupt | FlowControl::Exception => {}
            _ => work.push(i.next_ip32()),
        }
    }
    // Overlapping code: execution can fall through to an instruction that is not next in address order.
    for &ip in &seen {
        let next = decode(ip).next_ip32();
        if seen.range(ip + 1..).next() != Some(&next) { leaders.insert(next); }
    }
    let to = |t: u32| if outside(t) { format!("{{f_{t:08x}(c);return;}}") } else if seen.contains(&t) { format!("goto L{t:x};") } else { format!("{{unsupported(c,{t:#x}u);return;}}") };
    let catches = seen.iter().any(|&ip| { let i = decode(ip); (0..i.op_count()).any(|k| i.op_kind(k) == OpKind::Immediate32
        && m.eh.get(&i.immediate32()).is_some_and(|&info| img.u32(info + 12).unwrap_or(0) > 0)) });
    let head = if catches { format!("static void b_{start:08x}(Cpu*c)") } else { format!("void f_{start:08x}(Cpu*c)") };
    let (mut s, mut bad) = (format!("{head}{{"), vec![]);
    for &ip in seen.iter().filter(|&&ip| calls_setjmp(img, &decode(ip))) { write!(s, "SjFrame sj_{ip:x};").unwrap(); }
    writeln!(s, "goto L{start:x};").unwrap();
    for &ip in &seen {
        let i = decode(ip);
        if leaders.contains(&ip) { write!(s, "L{ip:x}:;").unwrap(); }
        let next = i.next_ip32();
        let mut falls = true;
        let line = match i.flow_control() {
            FlowControl::Call | FlowControl::IndirectCall if calls_setjmp(img, &i) => format!("sj_save(c,&sj_{ip:x});if(_setjmp(sj_{ip:x}.jb))sj_restore(c,&sj_{ip:x});"),
            FlowControl::Call => format!("push(c,{next:#x}u);f_{:08x}(c);", i.near_branch32()),
            FlowControl::IndirectCall => get(&i, 0).map(|t| format!("{{u32 t={t};push(c,{next:#x}u);dispatch(c,t);}}")).unwrap_or_default(),
            FlowControl::Return => { falls = false; format!("c->r[4]+={};return;", 4 + if i.op_count() > 0 { i.immediate16() as u32 } else { 0 }) }
            FlowControl::UnconditionalBranch => { falls = false; to(i.near_branch32()) }
            FlowControl::ConditionalBranch => match cond(i.condition_code()) { Some(x) if i.is_jcc_short_or_near() => format!("if({x}){}", to(i.near_branch32())),
                _ if i.mnemonic() == Mnemonic::Jcxz => format!("if(!(u16)c->r[1]){}", to(i.near_branch32())),
                _ if i.mnemonic() == Mnemonic::Jecxz => format!("if(!c->r[1]){}", to(i.near_branch32())),
                _ if i.mnemonic() == Mnemonic::Loop => format!("if(--c->r[1]){}", to(i.near_branch32())),
                _ => { bad.push(i.mnemonic()); format!("unsupported(c,{ip:#x}u);") } },
            FlowControl::IndirectBranch => { falls = false; let t: BTreeSet<u32> = jump_table(img, &i).into_iter().collect();
                if t.is_empty() { format!("{{dispatch(c,{});return;}}", get(&i, 0).unwrap_or("0".into())) }
                else { let mut w = format!("switch(R32(c,{})){{", ea(&i)); for t in t { write!(w, "case {t:#x}u:{}", to(t)).unwrap(); } w + &format!("default:unsupported(c,{ip:#x}u);return;}}") } }
            FlowControl::Interrupt | FlowControl::Exception => { falls = false; format!("unsupported(c,{ip:#x}u);return;") }
            _ => body(&i, !img.relocs.is_empty()).unwrap_or_else(|| { bad.push(i.mnemonic()); format!("unsupported(c,{ip:#x}u);") }),
        };
        s += &line;
        if falls && seen.range(ip + 1..).next() != Some(&next) { s += &to(next); }
        s.push('\n');
    }
    s += "}\n";
    if catches { writeln!(s, "void f_{start:08x}(Cpu*c){{EH_ENTRY(b_{start:08x})}}").unwrap(); }
    (s, bad)
}
