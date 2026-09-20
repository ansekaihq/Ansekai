/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/uring/uring.rs
*/

/** Module informations
 */
const _NAME: &str = "URING";

use std::{
    alloc::{Layout, alloc, dealloc},
    io, ptr,
};

use colored::Colorize;
/**
 * Sys modules
 */
use io_uring::{IoUring, opcode, types};

use crate::engine::{self, thread::thread::Thread};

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

    pub fn init(&mut self, thread: &Thread) -> io::Result<()> {
        let size: usize = 8192;

        let mut mmap = engine::unix::mmap::mmap::Mmap::new();
        let ptr = mmap.init_map(size);
        
        if ptr == libc::MAP_FAILED {
            return Err(io::Error::last_os_error());
        };

        let iov = libc::iovec {
            iov_base: ptr,
            iov_len: size,
        };

        unsafe {
            self.uring
                .submitter()
                .register_buffers(&[iov])
                .map_err(|e| io::Error::new(io::ErrorKind::Other, e))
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

    pub fn tick(&mut self, thread: &Thread) {}
}
