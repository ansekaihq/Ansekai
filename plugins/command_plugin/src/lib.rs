use std::os::raw::c_void;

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

extern "C" {
    pub fn ConnectionStatus(db: *mut Database) -> Status;
    pub fn Write(db: *mut Database);
    pub fn Read();
}

#[no_mangle]
pub extern "C" fn Execute(db: *mut Database) {
    WriteToDb(db);
}

pub fn WriteToDb(db: *mut Database) {
    unsafe {
        Write(db);
    }
}
