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

impl Database {
    pub fn Write(db: *mut Database, table: &str, data: Value) {
        let obj = match data.as_object() {
            Some(o) => o.clone(),
            None => {
                eprintln!("[Rust DB] Err: Data should be an valid JSON Object!");
                return;
            }
        };

        let mut columns = Vec::new();
        let mut values = Vec::new();

        for (key, val) in obj {
            columns.push(key);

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

        let db_addr = db as usize;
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
}
