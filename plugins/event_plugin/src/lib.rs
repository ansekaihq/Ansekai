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
pub extern "C" fn Start(db: *mut Database) {
    unsafe {
        let status = ConnectionStatus(db);

        Write(db);

        match status {
            Status::Healthy => println!("[Rust] Connection is healthy!"),
            Status::Lost => println!("[Rust] Connection is lost!"),
        }
    }
}

#[no_mangle]
pub extern "C" fn Tick(db: *mut Database) {}
