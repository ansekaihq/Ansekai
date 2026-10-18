use serde_json::Value;
use std::ffi::CString;
use std::os::raw::c_char;
use std::sync::OnceLock;
use tokio::runtime::Runtime;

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

static TOKIO_RT: OnceLock<Runtime> = OnceLock::new();

fn get_runtime() -> &'static Runtime {
    TOKIO_RT.get_or_init(|| {
        tokio::runtime::Builder::new_multi_thread()
            .worker_threads(2)
            .thread_name("anteiku-db-async")
            .enable_all()
            .build()
            .expect("[Rust Plugin] Tokio Runtime cannot started!")
    })
}

fn is_valid_identifier(s: &str) -> bool {
    !s.is_empty() && s.chars().all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '.')
}

fn is_valid_column_name(s: &str) -> bool {
    !s.is_empty() && s.chars().all(|c| c.is_ascii_alphanumeric() || c == '_')
}

fn format_cql_value(val: &Value) -> Option<String> {
    match val {
        Value::String(s) => {
            if let Some(raw_val) = s.strip_prefix("RAW:") {
                if !raw_val.is_empty()
                    && raw_val.chars().all(|c| {
                        c.is_ascii_alphanumeric()
                            || c == '_'
                            || c == '-'
                            || c == '('
                            || c == ')'
                            || c == ':'
                    })
                {
                    Some(raw_val.to_string())
                } else {
                    eprintln!("[Rust DB] Error: Unsafe RAW expression detected: '{}'", raw_val);
                    None
                }
            } else {
                let escaped = s.replace('\'', "''");
                Some(format!("'{}'", escaped))
            }
        }
        Value::Number(n) => Some(n.to_string()),
        Value::Bool(b) => Some(b.to_string()),
        Value::Null => Some("NULL".to_string()),
        _ => {
            let str_val = val.to_string();
            let escaped = str_val.replace('\'', "''");
            Some(format!("'{}'", escaped))
        }
    }
}

impl Database {
    fn execute_async(&self, query_str: String) {
        let db_addr = self as *const Database as usize;
        let rt = get_runtime();

        rt.spawn(async move {
            tokio::task::spawn_blocking(move || {
                let db_ptr = db_addr as *mut Database;
                if let Ok(query_c) = CString::new(query_str) {
                    unsafe {
                        Execute_(db_ptr, query_c.as_ptr());
                    }
                }
            })
            .await
            .ok();
        });
    }

    pub fn Write(&self, table: &str, data: Value) {
        if !is_valid_identifier(table) {
            eprintln!("[Rust DB] Error: Invalid table identifier: '{}'", table);
            return;
        }

        let obj = match data.as_object() {
            Some(o) => o,
            None => {
                eprintln!("[Rust DB] Error: Data must be a valid JSON Object!");
                return;
            }
        };

        if obj.is_empty() {
            eprintln!("[Rust DB] Error: Cannot write empty data object!");
            return;
        }

        let mut columns = Vec::new();
        let mut values = Vec::new();

        for (key, val) in obj {
            if !is_valid_column_name(key) {
                eprintln!("[Rust DB] Error: Invalid column name: '{}'", key);
                return;
            }

            match format_cql_value(val) {
                Some(formatted) => {
                    columns.push(key.clone());
                    values.push(formatted);
                }
                None => return,
            }
        }

        let query_str = format!(
            "INSERT INTO {} ({}) VALUES ({});",
            table,
            columns.join(", "),
            values.join(", ")
        );

        self.execute_async(query_str);
    }

    pub fn Update(&self, table: &str, data: Value, where_clause: Value) {
        if !is_valid_identifier(table) {
            eprintln!("[Rust DB] Error: Invalid table identifier: '{}'", table);
            return;
        }

        let data_obj = match data.as_object() {
            Some(o) => o,
            None => {
                eprintln!("[Rust DB] Error: Update data must be a valid JSON Object!");
                return;
            }
        };

        let where_obj = match where_clause.as_object() {
            Some(w) => w,
            None => {
                eprintln!("[Rust DB] Error: WHERE clause must be a valid JSON Object!");
                return;
            }
        };

        if data_obj.is_empty() {
            eprintln!("[Rust DB] Error: Update data cannot be empty!");
            return;
        }

        if where_obj.is_empty() {
            eprintln!("[Rust DB] Error: Unsafe UPDATE rejected! WHERE clause cannot be empty.");
            return;
        }

        let mut set_pairs = Vec::new();
        for (key, val) in data_obj {
            if !is_valid_column_name(key) {
                eprintln!("[Rust DB] Error: Invalid column name: '{}'", key);
                return;
            }

            match format_cql_value(val) {
                Some(formatted) => set_pairs.push(format!("{} = {}", key, formatted)),
                None => return,
            }
        }

        let mut where_pairs = Vec::new();
        for (key, val) in where_obj {
            if !is_valid_column_name(key) {
                eprintln!("[Rust DB] Error: Invalid WHERE column name: '{}'", key);
                return;
            }

            match format_cql_value(val) {
                Some(formatted) => where_pairs.push(format!("{} = {}", key, formatted)),
                None => return,
            }
        }

        let query_str = format!(
            "UPDATE {} SET {} WHERE {};",
            table,
            set_pairs.join(", "),
            where_pairs.join(" AND ")
        );

        self.execute_async(query_str);
    }

    pub fn Delete(&self, table: &str, where_clause: Value) {
        if !is_valid_identifier(table) {
            eprintln!("[Rust DB] Error: Invalid table identifier: '{}'", table);
            return;
        }

        let where_obj = match where_clause.as_object() {
            Some(w) => w,
            None => {
                eprintln!("[Rust DB] Error: WHERE clause must be a valid JSON Object!");
                return;
            }
        };

        if where_obj.is_empty() {
            eprintln!("[Rust DB] Error: Unsafe DELETE rejected! WHERE clause cannot be empty.");
            return;
        }

        let mut where_pairs = Vec::new();
        for (key, val) in where_obj {
            if !is_valid_column_name(key) {
                eprintln!("[Rust DB] Error: Invalid WHERE column name: '{}'", key);
                return;
            }

            match format_cql_value(val) {
                Some(formatted) => where_pairs.push(format!("{} = {}", key, formatted)),
                None => return,
            }
        }

        let query_str = format!(
            "DELETE FROM {} WHERE {};",
            table,
            where_pairs.join(" AND ")
        );

        self.execute_async(query_str);
    }
}
