/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/unix/mmap/mmap.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "MMAP";

/**
 * Sys modules
 */
use std::{ffi::c_void, ptr};

pub struct Mmap {}

impl Mmap {
    pub fn new() -> Self {
        Self {}
    }

    pub fn init_map(&mut self, size: usize) -> *mut c_void {
        // Init mmap
        // move to new module mmap impl
        let ptr = unsafe {
            libc::mmap(
                ptr::null_mut(),
                size,
                libc::PROT_READ | libc::PROT_WRITE,
                libc::MAP_PRIVATE | libc::MAP_ANONYMOUS,
                -1,
                0,
            )
        };

        return ptr;
    }
}
