use std::os::raw::c_void;

extern "C" {
    pub fn ConnectionStatus_(db: *mut Database) -> Status;
    pub fn Write_(db: *mut Database);
    pub fn Read_();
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
    // For now we will go with sync call
    pub fn Write(db: *mut Database) {
        unsafe {
            Write_(db);
        }
    }
}
