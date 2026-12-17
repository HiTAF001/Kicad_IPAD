//! Zstandard decompression (RFC 8878), for the files that KiCad keeps inside a board.

const MAX_BLOCK: usize = 128 << 10;

type Res<T> = Result<T, String>;

fn bad<T>(what: &str) -> Res<T> {
    Err(format!("zstd: {what}"))
}

/// Whole bytes from the front.
struct Bytes<'a>(&'a [u8]);

impl<'a> Bytes<'a> {
    fn take(&mut self, n: usize) -> Res<&'a [u8]> {
        if n > self.0.len() {
            return bad("the data ends early");
        }

        let (front, rest) = self.0.split_at(n);
        self.0 = rest;
        Ok(front)
    }

    fn number(&mut self, bytes: usize) -> Res<u64> {
        Ok(self.take(bytes)?.iter().rev().fold(0, |x, b| x << 8 | *b as u64))
    }
}

/// n bits (up to 56) from bit `from` on; what lies outside of the data is zero.
fn bits_at(data: &[u8], from: i64, n: u32) -> u64 {
    if from < 0 {
        let have = from + n as i64;
        return if have <= 0 { 0 } else { bits_at(data, 0, have as u32) << -from };
    }

    let byte = (from / 8) as usize;
    let word = match data.get(byte..byte + 8) {
        Some(w) => w.iter().rev().fold(0, |x, b| x << 8 | *b as u64),
        None => data.get(byte..).unwrap_or(&[]).iter().rev().fold(0, |x, b| x << 8 | *b as u64),
    };
    word >> (from % 8) & ((1 << n) - 1)
}

/// A bit stream that is read from its end; `left` is negative when more was read than there is.
struct Back<'a> {
    data: &'a [u8],
    left: i64,
}

impl<'a> Back<'a> {
    fn new(data: &'a [u8]) -> Res<Back<'a>> {
        match data.last() {
            // the highest bit that is set marks the end
            Some(b) if *b != 0 => Ok(Back { data, left: data.len() as i64 * 8 - 1 - b.leading_zeros() as i64 }),
            _ => bad("a bit stream without an end"),
        }
    }

    fn read(&mut self, n: u32) -> u64 {
        self.left -= n as i64;
        bits_at(self.data, self.left, n)
    }
}

#[derive(Clone, Copy, Default)]
struct Cell {
    symbol: u8,
    bits: u8,
    base: u16,
}

/// A table of finite state entropy codes.
#[derive(Clone)]
struct Fse {
    log: u32,
    cells: Vec<Cell>,
}

impl Fse {
    /// counts: how many cells each symbol has, -1 = one cell at the end. They fill the table.
    fn new(counts: &[i16], log: u32) -> Res<Fse> {
        let size = 1usize << log;
        let mut cells = vec![Cell::default(); size];
        let mut end = size;

        for (s, _) in counts.iter().enumerate().filter(|(_, c)| **c == -1) {
            end -= 1;
            cells[end].symbol = s as u8;
        }

        let mut at = 0;

        for (s, c) in counts.iter().enumerate() {
            for _ in 0..(*c).max(0) {
                cells[at].symbol = s as u8;

                loop {
                    at = (at + (size >> 1) + (size >> 3) + 3) & (size - 1);

                    if at < end || end == 0 {
                        break;
                    }
                }
            }
        }

        let mut next: Vec<u32> = counts.iter().map(|c| c.unsigned_abs() as u32).collect();

        for cell in &mut cells {
            let n = &mut next[cell.symbol as usize];

            if *n == 0 {
                return bad("a damaged table");
            }

            let bits = log.saturating_sub(n.ilog2());
            cell.bits = bits as u8;
            cell.base = ((*n << bits) as usize).wrapping_sub(size) as u16;
            *n += 1;
        }

        Ok(Fse { log, cells })
    }

    fn one(symbol: u8) -> Fse {
        Fse { log: 0, cells: vec![Cell { symbol, bits: 0, base: 0 }] }
    }

    /// Reads the counts, which are packed from the first bit on.
    fn read(input: &mut Bytes, max_log: u32, max_symbol: usize) -> Res<Fse> {
        let mut at = 4;
        let log = bits_at(input.0, 0, 4) as u32 + 5;

        if log > max_log {
            return bad("a table that is too large");
        }

        let mut left = 1i64 << log;
        let mut counts: Vec<i16> = Vec::new();

        while left > 0 {
            // a value of 0..=left+1; small ones take a bit less
            let n = (left + 1).ilog2() + 1;
            let short = (1 << n) - 2 - left;
            let half = 1i64 << (n - 1);
            let mut value = bits_at(input.0, at, n) as i64;

            if value & (half - 1) < short {
                value &= half - 1;
                at += n as i64 - 1;
            } else {
                value -= if value >= half { short } else { 0 };
                at += n as i64;
            }

            left -= (value - 1).abs();
            counts.push((value - 1) as i16);

            // after a symbol that does not occur: how many more do not
            while value == 1 {
                let more = bits_at(input.0, at, 2) as usize;
                at += 2;
                counts.resize(counts.len() + more, 0);

                if more < 3 || counts.len() > max_symbol {
                    break;
                }
            }

            if counts.len() > max_symbol + 1 {
                return bad("a table with unknown symbols");
            }
        }

        input.take((at as usize).div_ceil(8))?;

        if left < 0 {
            return bad("a damaged table");
        }

        Fse::new(&counts, log)
    }

    fn start(&self, input: &mut Back) -> usize {
        input.read(self.log) as usize
    }

    fn step(&self, state: &mut usize, input: &mut Back) {
        let c = self.cells[*state];
        *state = c.base as usize + input.read(c.bits as u32) as usize;
    }
}

/// Huffman codes, looked up by the next `log` bits: the symbol and the length of its code.
#[derive(Clone)]
struct Huffman {
    log: u32,
    cells: Vec<(u8, u8)>,
}

impl Huffman {
    fn read(input: &mut Bytes) -> Res<Huffman> {
        let head = input.number(1)? as usize;
        let mut weights: Vec<u8> = Vec::new();

        if head >= 128 {
            let n = head - 127;
            let packed = input.take(n.div_ceil(2))?;
            weights.extend((0..n).map(|i| if i % 2 == 0 { packed[i / 2] >> 4 } else { packed[i / 2] & 15 }));
        } else {
            let mut part = Bytes(input.take(head)?);
            let table = Fse::read(&mut part, 6, 15)?;
            let mut bits = Back::new(part.0)?;
            let mut states = [table.start(&mut bits), table.start(&mut bits)];

            // two states take turns until the bits are used up; then the other one has a last symbol
            for turn in 0.. {
                weights.push(table.cells[states[turn % 2]].symbol);
                table.step(&mut states[turn % 2], &mut bits);

                if bits.left < 0 {
                    weights.push(table.cells[states[(turn + 1) % 2]].symbol);
                    break;
                }

                if weights.len() > 255 {
                    return bad("too many codes");
                }
            }
        }

        // the last weight is what is missing to a power of two
        let sum: u32 = weights.iter().map(|w| (1 << w) >> 1).sum();

        if sum == 0 || sum >= 1 << 11 || weights.len() > 255 {
            return bad("damaged codes");
        }

        let log = sum.ilog2() + 1;
        let rest = (1 << log) - sum;

        if !rest.is_power_of_two() {
            return bad("damaged codes");
        }

        weights.push(rest.ilog2() as u8 + 1);
        let mut cells = Vec::with_capacity(1 << log);

        for w in 1..=log as u8 {
            for (s, _) in weights.iter().enumerate().filter(|(_, x)| **x == w) {
                cells.resize(cells.len() + (1 << (w - 1)), (s as u8, log as u8 + 1 - w));
            }
        }

        if cells.len() != 1 << log {
            return bad("damaged codes");
        }

        Ok(Huffman { log, cells })
    }

    fn decode(&self, data: &[u8], count: usize, out: &mut Vec<u8>) -> Res<()> {
        let mut bits = Back::new(data)?;

        for _ in 0..count {
            let (symbol, length) = self.cells[bits_at(data, bits.left - self.log as i64, self.log) as usize];
            out.push(symbol);
            bits.left -= length as i64;

            if bits.left < 0 {
                return bad("a stream that is too short");
            }
        }

        if bits.left == 0 { Ok(()) } else { bad("a stream that is too long") }
    }
}

/// First value and number of extra bits of a length code.
fn length_code(code: u8, direct: u8, first: u32, extra: &[u8]) -> Res<(usize, u32)> {
    if code < direct {
        return Ok(((code as u32 + first) as usize, 0));
    }

    let i = (code - direct) as usize;

    if i >= extra.len() {
        return bad("an unknown length");
    }

    let before: u32 = extra[..i].iter().map(|b| 1u32 << b).sum();
    Ok(((direct as u32 + first + before) as usize, extra[i] as u32))
}

const LITERALS_EXTRA: [u8; 20] = [1, 1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16];
const MATCH_EXTRA: [u8; 21] = [1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16];

/// The tables that the format has for lengths of literals, offsets and lengths of matches.
fn common_table(kind: usize) -> Res<Fse> {
    const LITERALS: [i16; 36] =
        [4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1];
    const OFFSETS: [i16; 29] =
        [1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1];
    let mut matches = [1i16; 53];
    matches[1..9].copy_from_slice(&[4, 3, 2, 2, 2, 2, 2, 2]);
    matches[46..].fill(-1);

    match kind {
        0 => Fse::new(&LITERALS, 6),
        1 => Fse::new(&OFFSETS, 5),
        _ => Fse::new(&matches, 6),
    }
}

/// What a frame carries from block to block.
struct Frame {
    huffman: Option<Huffman>,
    /// Lengths of literals, offsets, lengths of matches.
    tables: [Option<Fse>; 3],
    recent: [usize; 3],
    /// Where the frame begins in the output, and the most that the output may hold.
    begin: usize,
    limit: usize,
}

impl Frame {
    fn room(&self, out: &[u8], more: usize) -> Res<()> {
        if more > self.limit - out.len().min(self.limit) { bad("more data than allowed") } else { Ok(()) }
    }

    fn literals(&mut self, input: &mut Bytes) -> Res<Vec<u8>> {
        let head = *input.0.first().ok_or("zstd: an empty block")?;
        let (kind, format) = (head & 3, head >> 2 & 3);

        if kind < 2 {
            let (bytes, shift) = [(1, 3), (2, 4), (1, 3), (3, 4)][format as usize];
            let size = (input.number(bytes)? >> shift) as usize;

            if size > MAX_BLOCK {
                return bad("a block that is too large");
            }

            return Ok(if kind == 0 { input.take(size)?.to_vec() } else { vec![input.take(1)?[0]; size] });
        }

        let (bytes, width) = [(3, 10), (3, 10), (4, 14), (5, 18)][format as usize];
        let sizes = input.number(bytes)? >> 4;
        let size = (sizes & ((1 << width) - 1)) as usize;
        let mut part = Bytes(input.take((sizes >> width) as usize)?);

        if size > MAX_BLOCK {
            return bad("a block that is too large");
        }

        if kind == 2 {
            self.huffman = Some(Huffman::read(&mut part)?);
        }

        let codes = self.huffman.as_ref().ok_or("zstd: no codes yet")?;
        let mut out = Vec::with_capacity(size);

        if format == 0 {
            codes.decode(part.0, size, &mut out)?;
            return Ok(out);
        }

        let lengths = [part.number(2)? as usize, part.number(2)? as usize, part.number(2)? as usize];
        let each = size.div_ceil(4);

        for n in lengths {
            codes.decode(part.take(n)?, each, &mut out)?;
        }

        codes.decode(part.0, size.checked_sub(3 * each).ok_or("zstd: too few literals")?, &mut out)?;
        Ok(out)
    }

    fn offset(&mut self, value: usize, no_literals: bool) -> usize {
        if value > 3 {
            self.recent = [value - 3, self.recent[0], self.recent[1]];
            return self.recent[0];
        }

        let [a, b, c] = self.recent;
        self.recent = match value + no_literals as usize {
            1 => [a, b, c],
            2 => [b, a, c],
            3 => [c, a, b],
            _ => [a - 1, a, b],
        };
        self.recent[0]
    }

    fn block(&mut self, data: &[u8], out: &mut Vec<u8>) -> Res<()> {
        let mut input = Bytes(data);
        let literals = self.literals(&mut input)?;
        let mut literals = Bytes(&literals);
        let count = match input.number(1)? as usize {
            n if n < 128 => n,
            255 => input.number(2)? as usize + 0x7f00,
            n => ((n - 128) << 8) + input.number(1)? as usize,
        };

        if count > 0 {
            let modes = input.number(1)?;

            for kind in 0..3 {
                let (log, symbols) = [(9, 35), (8, 31), (9, 52)][kind];

                match modes >> (6 - 2 * kind) & 3 {
                    0 => self.tables[kind] = Some(common_table(kind)?),
                    1 => self.tables[kind] = Some(Fse::one(input.take(1)?[0])),
                    2 => self.tables[kind] = Some(Fse::read(&mut input, log, symbols)?),
                    _ => {}
                }
            }

            let tables = std::mem::take(&mut self.tables);
            let [Some(lit), Some(off), Some(mat)] = &tables else { return bad("no tables yet") };
            let mut bits = Back::new(input.0)?;
            let mut l = lit.start(&mut bits);
            let mut o = off.start(&mut bits);
            let mut m = mat.start(&mut bits);

            for i in 0..count {
                let code = off.cells[o].symbol as u32;

                if code > 31 {
                    return bad("an offset that is too large");
                }

                let value = (1usize << code) + bits.read(code) as usize;
                let (base, extra) = length_code(mat.cells[m].symbol, 32, 3, &MATCH_EXTRA)?;
                let length = base + bits.read(extra) as usize;
                let (base, extra) = length_code(lit.cells[l].symbol, 16, 0, &LITERALS_EXTRA)?;
                let before = base + bits.read(extra) as usize;

                if i + 1 < count {
                    lit.step(&mut l, &mut bits);
                    mat.step(&mut m, &mut bits);
                    off.step(&mut o, &mut bits);
                }

                if bits.left < 0 {
                    return bad("the sequences end early");
                }

                self.room(out, before + length)?;
                out.extend_from_slice(literals.take(before)?);
                let offset = self.offset(value, before == 0);

                if offset == 0 || offset > out.len() - self.begin {
                    return bad("an offset before the beginning");
                }

                let from = out.len() - offset;

                if offset >= length {
                    out.extend_from_within(from..from + length);
                } else {
                    // a match that runs into itself repeats
                    (from..from + length).for_each(|k| out.push(out[k]));
                }
            }

            self.tables = tables;
        }

        self.room(out, literals.0.len())?;
        out.extend_from_slice(literals.0);
        Ok(())
    }
}

fn frame(input: &mut Bytes, limit: usize, out: &mut Vec<u8>) -> Res<()> {
    let head = input.number(1)? as usize;
    let single = head >> 5 & 1;
    input.take(1 - single)?; // the size of the window: everything is kept here

    if head & 8 != 0 || input.number([0, 1, 2, 4][head & 3])? != 0 {
        return bad("a dictionary is needed");
    }

    let size = input.number([single, 2, 4, 8][head >> 6])?;

    if size > limit as u64 {
        return bad("more data than allowed");
    }

    let mut f = Frame { huffman: None, tables: [None, None, None], recent: [1, 4, 8], begin: out.len(), limit };

    loop {
        let head = input.number(3)? as usize;
        let size = head >> 3;

        if size > MAX_BLOCK {
            return bad("a block that is too large");
        }

        match head >> 1 & 3 {
            0 => {
                f.room(out, size)?;
                out.extend_from_slice(input.take(size)?);
            }
            1 => {
                f.room(out, size)?;
                out.resize(out.len() + size, input.take(1)?[0]);
            }
            2 => f.block(input.take(size)?, out)?,
            _ => return bad("an unknown block"),
        }

        if head & 1 != 0 {
            break;
        }
    }

    input.take(if head & 4 != 0 { 4 } else { 0 })?; // the checksum
    Ok(())
}

/// Whether the data begins as zstd files do.
pub fn is_packed(data: &[u8]) -> bool {
    data.starts_with(&[0x28, 0xb5, 0x2f, 0xfd])
}

/// Unpacks all frames of `data`; `limit` is the most bytes the result may have.
pub fn unpack(data: &[u8], limit: usize) -> Result<Vec<u8>, String> {
    let mut input = Bytes(data);
    let mut out = Vec::new();

    if data.is_empty() {
        return bad("no data");
    }

    while !input.0.is_empty() {
        match input.number(4)? {
            0xfd2f_b528 => frame(&mut input, limit, &mut out)?,
            0x184d_2a50..=0x184d_2a5f => {
                let n = input.number(4)? as usize;
                input.take(n)?;
            }
            _ => return bad("not a zstd file"),
        }
    }

    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// 60 lines as they stand in STEP files.
    fn text() -> String {
        let mut s: u64 = 1;
        let mut next = || {
            s = (s * 1103515245 + 12345) & 0x7fff_ffff;
            (s >> 16) % 1000
        };
        (0..60).map(|i| format!("#{i}=CARTESIAN_POINT('',({}.,{}.5,{}.E-1));\n", next(), next(), next())).collect()
    }

    const TEXT: &str = "28b52ffd60a509551100d6e75518706ba1d89c20d140fe3546acdc99246da2ccda83fdff0a225b004b004a00570f0ea131df\
        1ab31013afe4907a8dac8f42acaefefb1d52e56b3c0b29d99e09cbf010a27a5185dc3a9c23850c9c9a87850e31cd03000214\
        1418a080940c8bb942ac96100808090c0e184090a0c18105030b0a3050b04060c070106e67aa542a8df75830c6443adda2e1\
        eec387f6e6e50a319a39cf5067a4ab762157348ce9ca35bd1932f6cc884286b9aa4bb590b9df81fc0fe4fa9518622333dafc\
        cabb7e08b9a64ecf400a711ab3cd423c5c3f77bccec0f62aa48e3fe70cb96f209ac69c510d3d5adb22a2a2898aaf7f738869\
        aeb9a8442cce30219c9a5d494fef452144e74d85c5c1a17f1bc2618e757521c3cbde467166bd71058356d6d6cccbcacc2ee4\
        f5fdfb1442963f0e8b9d83a83e77165266cb73b890d6cd3d3e991d96851c3fb86ec8f17b954521c4317fa68aca561a26e4fa\
        5b6318e29f8780c7a8214c8b4a207521c3de01602d4e3a419930e589c4c79703804372e8bc11ea8f05be79589b48d4233e18\
        40e523120f4c3fb68274411119a1c221a511a58351f054c3276e3508ead9635e3341446f3fee259bccc4311d7e4a80c86283\
        f51a774ae8a5573825656d0f5ded568e5b062534327cad638bf6da7421300103026a50a9d7e4d4bc62185d04b06dc3437c2b\
        13c1b1e4a77382db076b2df564eafcc66501436c342fd2adf18caf1e37d735bebf14dc573f365c86aeffe820dac893e61807\
        d7aff4f0ffc1035ecf540f495b05";

    fn bytes(hex: &str) -> Vec<u8> {
        (0..hex.len() / 2).map(|i| u8::from_str_radix(&hex[2 * i..2 * i + 2], 16).unwrap()).collect()
    }

    #[test]
    fn a_small_frame() {
        assert_eq!(unpack(&bytes(TEXT), 1 << 20).unwrap(), text().as_bytes());
        assert!(unpack(&bytes(TEXT), 100).is_err(), "more than the limit");
    }

    #[test]
    fn damaged_frames_end() {
        let good = bytes(TEXT);

        for i in 0..good.len() {
            let _ = unpack(&good[..i], 1 << 20);

            for x in [1u8, 0x80, 0xff] {
                let mut bad = good.clone();
                bad[i] ^= x;
                let _ = unpack(&bad, 1 << 20);
            }
        }

        assert!(unpack(b"", 10).is_err() && unpack(b"hello world", 10).is_err());
    }
}
