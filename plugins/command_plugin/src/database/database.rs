use serde_json::Value;
use std::ffi::CString;
use std::os::raw::c_char;
use std::os::raw::c_void;

use std::collections::HashMap;

extern "C" {
    pub fn ConnectionStatus_(db: *mut Database) -> Status;
    pub fn Execute_(db: *mut Database, query: *const c_char);
}

#[repr(i32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum Status {
    Healthy = 0,
    Lost = 1,
}

#[repr(C)]
pub struct Database {
    _private: [u8; 0],
}

impl Database {
    pub fn Write(db: *mut Database, table: &str, data: Value) {
        let obj = data.as_object().expect("Veri bir JSON objesi olmalı!");

        let mut columns = Vec::new();
        let mut values = Vec::new();

        for (key, val) in obj {
            columns.push(key.clone());

            let formatted_val = match val {
                Value::String(s) => {
                    if let Some(raw_val) = s.strip_prefix("RAW:") {
                        raw_val.to_string()
                    } else {
                        format!("'{}'", s)
                    }
                }
                Value::Number(n) => n.to_string(),
                Value::Bool(b) => b.to_string(),
                Value::Null => "NULL".to_string(),
                _ => format!("'{}'", val),
            };

            values.push(formatted_val);
        }

        let query_str = format!(
            "INSERT INTO {} ({}) VALUES ({});",
            table,
            columns.join(", "),
            values.join(", ")
        );

        let query = CString::new(query_str).expect("CString oluşturulamadı!");

        unsafe {
            Execute_(db, query.as_ptr());
        }
    }
}
