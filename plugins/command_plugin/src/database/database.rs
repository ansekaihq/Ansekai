use serde_json::Value;
use std::ffi::{CStr, CString};
use std::os::raw::c_char;
use std::sync::OnceLock;
use tokio::runtime::Runtime;

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct CassUuid {
    pub time_and_version: u64,
    pub clock_seq_and_node: u64,
}

impl CassUuid {
    pub fn to_string(&self) -> String {
        format!(
            "{:08x}-{:04x}-{:04x}-{:04x}-{:012x}",
            (self.time_and_version >> 32) as u32,
            ((self.time_and_version >> 16) & 0xffff) as u16,
            (self.time_and_version & 0xffff) as u16,
            (self.clock_seq_and_node >> 48) as u16,
            self.clock_seq_and_node & 0x0000ffffffffffff
        )
    }
}

#[repr(i32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum DataType {
    TypeUuid = 0,
    TypeChar = 1,
    TypeText = 2,
    TypeInt64 = 3,
    TypeInt32 = 4,
    TypeInt16 = 5,
    TypeBool = 6,
    TypeUndefined = 7,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub union DataValue {
    pub uuid_data_: CassUuid,
    pub text_data: *const c_char,
    pub int8_data: i8,
    pub int64_data_: i64,
    pub int32_data_: i32,
    pub int16_data_: i16,
    pub bool_data_: u8,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct Column {
    pub key_: *const c_char,
    pub type_: DataType,
    pub value_: DataValue,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct Row {
    pub columns: *mut Column,
    pub column_size: usize,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct Response {
    pub rows: *mut Row,
    pub size: usize,
}

extern "C" {
    pub fn ConnectionStatus_(db: *mut Database) -> Status;
    pub fn Execute_(db: *mut Database, query: *const c_char);
    pub fn Read_(
        db: *mut Database,
        table: *const c_char,
        columns: *const *const c_char,
        columns_size: usize,
        conditions: *const *const c_char,
        conditions_size: usize,
    ) -> Response;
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

    pub fn Read(&self, table: &str, where_clause: Value) -> Vec<Value> {
        if !is_valid_identifier(table) {
            eprintln!("[Rust DB] Error: Invalid table identifier: '{}'", table);
            return Vec::new();
        }

        let table_cstr = match CString::new(table) {
            Ok(c) => c,
            Err(_) => return Vec::new(),
        };

        let mut col_cstrings = Vec::new();
        let mut cond_cstrings = Vec::new();

        if let Some(where_obj) = where_clause.as_object() {
            for (key, val) in where_obj {
                if !is_valid_column_name(key) {
                    eprintln!("[Rust DB] Error: Invalid WHERE column name: '{}'", key);
                    return Vec::new();
                }

                if let Some(formatted) = format_cql_value(val) {
                    if let (Ok(k), Ok(v)) = (CString::new(key.as_str()), CString::new(formatted)) {
                        col_cstrings.push(k);
                        cond_cstrings.push(v);
                    }
                }
            }
        }

        let col_ptrs: Vec<*const c_char> = col_cstrings.iter().map(|c| c.as_ptr()).collect();
        let cond_ptrs: Vec<*const c_char> = cond_cstrings.iter().map(|c| c.as_ptr()).collect();

        let db_ptr = self as *const Database as *mut Database;

        let response = unsafe {
            Read_(
                db_ptr,
                table_cstr.as_ptr(),
                if col_ptrs.is_empty() {
                    std::ptr::null()
                } else {
                    col_ptrs.as_ptr()
                },
                col_ptrs.len(),
                if cond_ptrs.is_empty() {
                    std::ptr::null()
                } else {
                    cond_ptrs.as_ptr()
                },
                cond_ptrs.len(),
            )
        };

        let mut results = Vec::with_capacity(response.size);

        unsafe {
            if !response.rows.is_null() {
                for i in 0..response.size {
                    let row = *response.rows.add(i);
                    let mut row_map = serde_json::Map::new();

                    if !row.columns.is_null() {
                        for j in 0..row.column_size {
                            let col = *row.columns.add(j);
                            if col.key_.is_null() {
                                continue;
                            }

                            let key = CStr::from_ptr(col.key_).to_string_lossy().into_owned();
                            let val = match col.type_ {
                                DataType::TypeUuid => {
                                    Value::String(col.value_.uuid_data_.to_string())
                                }
                                DataType::TypeChar => {
                                    Value::Number(col.value_.int8_data.into())
                                }
                                DataType::TypeText | DataType::TypeUndefined => {
                                    if !col.value_.text_data.is_null() {
                                        let s = CStr::from_ptr(col.value_.text_data)
                                            .to_string_lossy()
                                            .into_owned();
                                        Value::String(s)
                                    } else {
                                        Value::Null
                                    }
                                }
                                DataType::TypeInt16 => {
                                    Value::Number(col.value_.int16_data_.into())
                                }
                                DataType::TypeInt32 => {
                                    Value::Number(col.value_.int32_data_.into())
                                }
                                DataType::TypeInt64 => {
                                    Value::Number(col.value_.int64_data_.into())
                                }
                                DataType::TypeBool => {
                                    Value::Bool(col.value_.bool_data_ != 0)
                                }
                            };

                            row_map.insert(key, val);
                        }
                    }

                    results.push(Value::Object(row_map));
                }
            }
        }

        results
    }
}
