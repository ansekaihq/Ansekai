/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/uring/uring.rs
*/

/** Module informations
 */
const _NAME: &str = "URING";

use std::{
    alloc::{Layout, alloc},
    io,
};

use colored::Colorize;
/**
 * Sys modules
 */
use io_uring::IoUring;

/**
 * Internal Anteiku modules
 */

/**
 * Uring structure
 */
pub struct Uring {
    uring: IoUring,
}

impl Uring {
    pub fn new() -> Self {
        Self {
            uring: IoUring::new(8).expect(&format!(
                "[{}] Error accourded while setup io uring.",
                _NAME.red()
            )),
        }
    }

    pub fn init(&mut self) -> io::Result<()> {
        let size: usize = 8192;
        let layout = Layout::from_size_align(size, 4096).expect(&format!(
            "[{}] Invalid layout size or alignment.",
            _NAME.red()
        ));

        let ptr = unsafe { alloc(layout) };
        if ptr.is_null() {
            return Err(io::Error::new(
                io::ErrorKind::Other,
                format!("[{}] Invalid layout addr pointer.", _NAME.red()),
            ));
        }

        let iov = libc::iovec {
            iov_base: ptr as *mut libc::c_void,
            iov_len: size,
        };

        unsafe {
            self.uring
                .submitter()
                .register_buffers(&[iov])
                .expect(&format!(
                    "[{}] Error accourded while register buffers to uring.",
                    _NAME.red()
                ));
        }

        println!(
            "[{}] Uring buffer allocated on the memory for thread [{:?}].",
            _NAME.bright_blue(),
            std::thread::current().id()
        );

        Ok(())
    }

    pub fn tick(&mut self) {}
}
