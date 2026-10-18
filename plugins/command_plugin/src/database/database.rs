use std::ffi::CString;
use std::os::raw::c_char;
use std::os::raw::c_void;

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
    pub fn Write(db: *mut Database) {
        let query = CString::new(
            "INSERT INTO anteiku.test_table (id, created_at, name) VALUES (3ccbb4db-769b-4b65-a614-58ca2cfe3b3d, '2026-10-18T17:59:55.398Z', 'TEST');"
        ).expect("CString oluşturulamadı!");

        unsafe {
            Execute_(db, query.as_ptr());
        }
    }
}
