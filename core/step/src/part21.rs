//! Reader of the exchange structure (ISO 10303-21): entities with their arguments, not yet interpreted.

use std::collections::HashMap;

/// One argument of an entity.
#[derive(Debug, Clone, PartialEq)]
pub enum Value {
    Ref(u64),
    Int(i64),
    Real(f64),
    Str(String),
    /// `.NAME.` without the dots
    Enum(String),
    List(Vec<Value>),
    /// For example LENGTH_MEASURE(1.0)
    Typed(String, Vec<Value>),
    Binary,
    /// `$`
    Null,
    /// `*`
    Derived,
}

impl Value {
    pub fn as_ref(&self) -> Option<u64> {
        if let Value::Ref(id) = self { Some(*id) } else { None }
    }

    /// A number, also inside a typed value.
    pub fn as_f64(&self) -> Option<f64> {
        match self {
            Value::Real(x) => Some(*x),
            Value::Int(x) => Some(*x as f64),
            Value::Typed(_, v) if v.len() == 1 => v[0].as_f64(),
            _ => None,
        }
    }

    pub fn as_i64(&self) -> Option<i64> {
        if let Value::Int(x) = self { Some(*x) } else { None }
    }

    pub fn as_str(&self) -> Option<&str> {
        if let Value::Str(s) = self { Some(s) } else { None }
    }

    pub fn as_enum(&self) -> Option<&str> {
        if let Value::Enum(s) = self { Some(s) } else { None }
    }

    pub fn as_list(&self) -> Option<&[Value]> {
        if let Value::List(v) = self { Some(v) } else { None }
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct Record {
    pub name: String,
    pub args: Vec<Value>,
}

/// One record for `#1=LINE(...)`, several for a complex instance `#1=(A() B(1.))`.
#[derive(Debug, Clone, PartialEq)]
pub struct Entity {
    pub records: Vec<Record>,
}

impl Entity {
    pub fn record(&self, name: &str) -> Option<&Record> {
        self.records.iter().find(|r| r.name == name)
    }

    /// The first record's name.
    pub fn name(&self) -> &str {
        self.records.first().map_or("", |r| &r.name)
    }

    pub fn is(&self, name: &str) -> bool {
        self.record(name).is_some()
    }
}

#[derive(Debug, Default)]
pub struct StepFile {
    entities: HashMap<u64, Entity>,
    order: Vec<u64>,
}

impl StepFile {
    /// Damaged entities are left out; only a file without any data section is an error.
    pub fn parse(data: &[u8]) -> Result<StepFile, String> {
        let mut file = StepFile::default();

        if file.read(data) {
            return Ok(file);
        }

        // a string without an end in the header hides the rest: begin at the line "DATA;"
        let line = data.windows(6).position(|w| w[0] <= b' ' && w[1..].eq_ignore_ascii_case(b"DATA;"));

        match line {
            Some(at) if file.read(&data[at..]) => Ok(file),
            _ => Err("not a STEP file".to_string()),
        }
    }

    /// Reads the data sections; false when there is none.
    fn read(&mut self, data: &[u8]) -> bool {
        let mut s = Scanner { data, pos: 0 };
        let mut in_data = false;
        let mut found = false;

        while s.peek().is_some() {
            let start = s.pos;

            if in_data {
                if let Some((id, entity)) = s.entity() {
                    if self.entities.insert(id, entity).is_none() {
                        self.order.push(id);
                    }

                    continue;
                }

                s.pos = start;
            }

            match s.name().as_str() {
                "DATA" => {
                    in_data = true;
                    found = true;
                }
                "ENDSEC" => in_data = false,
                _ => {}
            }

            s.skip_statement();
        }

        found
    }

    pub fn get(&self, id: u64) -> Option<&Entity> {
        self.entities.get(&id)
    }

    /// In the order of the file.
    pub fn ids(&self) -> &[u64] {
        &self.order
    }

    /// The entities that contain a record of this name, in the order of the file.
    pub fn all<'a>(&'a self, name: &'a str) -> impl Iterator<Item = (u64, &'a Entity)> + 'a {
        self.order.iter().filter_map(move |id| self.get(*id).filter(|e| e.is(name)).map(|e| (*id, e)))
    }

    pub fn len(&self) -> usize {
        self.order.len()
    }

    pub fn is_empty(&self) -> bool {
        self.order.is_empty()
    }
}

const MAX_DEPTH: usize = 64;

struct Scanner<'a> {
    data: &'a [u8],
    pos: usize,
}

impl Scanner<'_> {
    fn byte(&self) -> Option<u8> {
        self.data.get(self.pos).copied()
    }

    /// The next byte that is not white space or part of a comment.
    fn peek(&mut self) -> Option<u8> {
        loop {
            match self.byte()? {
                c if c <= b' ' => self.pos += 1,
                b'/' if self.data.get(self.pos + 1) == Some(&b'*') => {
                    let rest = &self.data[self.pos + 2..];
                    self.pos = rest.windows(2).position(|w| w == b"*/").map_or(self.data.len(), |n| self.pos + n + 4);
                }
                c => return Some(c),
            }
        }
    }

    fn eat(&mut self, want: u8) -> Option<()> {
        if self.peek()? == want {
            self.pos += 1;
            Some(())
        } else {
            None
        }
    }

    fn take_while(&mut self, ok: impl Fn(u8) -> bool) -> &str {
        let start = self.pos;

        while self.byte().is_some_and(&ok) {
            self.pos += 1;
        }

        std::str::from_utf8(&self.data[start..self.pos]).unwrap_or("")
    }

    fn name(&mut self) -> String {
        self.peek();
        self.take_while(|c| c.is_ascii_alphanumeric() || c == b'_' || c == b'-').to_ascii_uppercase()
    }

    /// Goes behind the next `;` that is not inside a string or comment.
    fn skip_statement(&mut self) {
        while let Some(c) = self.peek() {
            self.pos += 1;

            match c {
                b';' => return,
                b'\'' | b'"' => {
                    while self.byte().is_some_and(|x| x != c) {
                        self.pos += 1;
                    }

                    self.pos += 1;
                }
                _ => {}
            }
        }
    }

    /// `#1=NAME(...);` or `#1=(A(...) B(...));`
    fn entity(&mut self) -> Option<(u64, Entity)> {
        self.eat(b'#')?;
        let id = self.take_while(|c| c.is_ascii_digit()).parse().ok()?;
        self.eat(b'=')?;
        let mut records = Vec::new();

        if self.peek()? == b'(' {
            self.pos += 1;

            while self.peek()? != b')' {
                records.push(self.record()?);
            }

            self.pos += 1;
        } else {
            records.push(self.record()?);
        }

        self.eat(b';')?;
        Some((id, Entity { records }))
    }

    fn record(&mut self) -> Option<Record> {
        let name = self.name();

        if name.is_empty() {
            return None;
        }

        Some(Record { name, args: self.list(0)? })
    }

    fn list(&mut self, depth: usize) -> Option<Vec<Value>> {
        let mut out = Vec::new();
        self.eat(b'(')?;

        if depth > MAX_DEPTH {
            return None;
        }

        if self.peek()? == b')' {
            self.pos += 1;
            return Some(out);
        }

        loop {
            out.push(self.value(depth)?);

            match self.peek()? {
                b',' => self.pos += 1,
                b')' => {
                    self.pos += 1;
                    return Some(out);
                }
                _ => return None,
            }
        }
    }

    fn value(&mut self, depth: usize) -> Option<Value> {
        match self.peek()? {
            b'#' => {
                self.pos += 1;
                self.take_while(|c| c.is_ascii_digit()).parse().ok().map(Value::Ref)
            }
            b'(' => self.list(depth + 1).map(Value::List),
            b'$' => {
                self.pos += 1;
                Some(Value::Null)
            }
            b'*' => {
                self.pos += 1;
                Some(Value::Derived)
            }
            b'\'' => self.string(),
            b'"' => {
                self.pos += 1;
                self.take_while(|c| c != b'"');
                self.eat(b'"')?;
                Some(Value::Binary)
            }
            b'.' if !self.data.get(self.pos + 1)?.is_ascii_digit() => {
                self.pos += 1;
                let name = self.take_while(|c| c.is_ascii_alphanumeric() || c == b'_').to_ascii_uppercase();
                self.eat(b'.')?;
                Some(Value::Enum(name))
            }
            c if c.is_ascii_digit() || matches!(c, b'+' | b'-' | b'.') => self.number(),
            c if c.is_ascii_alphabetic() => {
                let name = self.name();
                Some(Value::Typed(name, self.list(depth + 1)?))
            }
            _ => None,
        }
    }

    fn number(&mut self) -> Option<Value> {
        let text = self.take_while(|c| c.is_ascii_digit() || matches!(c, b'+' | b'-' | b'.' | b'e' | b'E'));

        if text.bytes().any(|c| matches!(c, b'.' | b'e' | b'E')) {
            text.parse().ok().filter(|x: &f64| x.is_finite()).map(Value::Real)
        } else {
            text.parse().ok().map(Value::Int)
        }
    }

    /// Bytes outside ASCII are taken as Latin-1; '' is one quote.
    fn string(&mut self) -> Option<Value> {
        let mut out = String::new();
        self.pos += 1;

        loop {
            let c = self.byte()?;
            self.pos += 1;

            if c == b'\'' {
                if self.byte() != Some(b'\'') {
                    return Some(Value::Str(out));
                }

                self.pos += 1;
            }

            out.push(char::from(c));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn read(body: &str) -> StepFile {
        StepFile::parse(format!("ISO-10303-21;\nHEADER;\nFILE_NAME('DATA;');\nENDSEC;\nDATA;\n{body}\nENDSEC;\nEND-ISO-10303-21;").as_bytes())
            .unwrap()
    }

    #[test]
    fn arguments() {
        let f = read("#10 = THING ( 'it''s', #3, 1, -3, +2, 1., 1.E-3, -.5, .T., $, *, \"0F\", (#1,(2,3.)), LENGTH_MEASURE(1.5), () ) ;");
        let a = &f.get(10).unwrap().records[0].args;
        assert_eq!(f.get(10).unwrap().name(), "THING");
        assert_eq!(a[0].as_str(), Some("it's"));
        assert_eq!(a[1].as_ref(), Some(3));
        assert_eq!((a[2].as_i64(), a[3].as_i64(), a[4].as_i64()), (Some(1), Some(-3), Some(2)));
        assert_eq!((a[5].as_f64(), a[6].as_f64(), a[7].as_f64()), (Some(1.0), Some(0.001), Some(-0.5)));
        assert_eq!(a[8].as_enum(), Some("T"));
        assert_eq!((&a[9], &a[10], &a[11]), (&Value::Null, &Value::Derived, &Value::Binary));
        assert_eq!(a[12].as_list().unwrap()[1].as_list().unwrap()[1], Value::Real(3.0));
        assert_eq!(a[13].as_f64(), Some(1.5));
        assert_eq!(a[14].as_list().unwrap().len(), 0);
    }

    #[test]
    fn complex_comments_and_damage() {
        let f = read("/* #9=A(); */ #1=(A() B(1.)\n C(#3));\n#2=BROKEN((1,2;\n#3=X(/* ; */ 'a;b');#4=;\n#5=Y(;#6=Z();");
        assert_eq!(f.ids(), &[1, 3, 6]);
        assert!(f.get(1).unwrap().is("C"));
        assert_eq!(f.all("B").count(), 1);
        assert_eq!(f.get(3).unwrap().records[0].args[0].as_str(), Some("a;b"));
    }

    #[test]
    fn latin1_and_missing_data() {
        let f = StepFile::parse(b"DATA;\n#1=P('\xB5m');\nENDSEC;\nDATA;#2=Q();").unwrap();
        assert_eq!(f.get(1).unwrap().records[0].args[0].as_str(), Some("\u{b5}m"));
        assert_eq!(f.len(), 2);
        assert!(StepFile::parse(b"solid cube").is_err());
        assert!(StepFile::parse(b"").is_err());
        assert!(StepFile::parse(b"DATA;#1=A('").unwrap().is_empty());
    }

    #[test]
    fn a_header_with_a_lost_quote() {
        let f = StepFile::parse(b"HEADER;\nFILE_NAME(part.step','',(''));\nENDSEC;\nDATA;\n#1=P('a');\nENDSEC;").unwrap();
        assert_eq!(f.get(1).unwrap().records[0].args[0].as_str(), Some("a"));
    }
}
