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

use crate::engine::thread::thread::Thread;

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
        // Init mmap
        // move to new module mmap impl
        let size: usize = 8192;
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

        opcode::AcceptMulti::new(types::Fd(thread.socket_tcp.fd));

        Ok(())
    }

    pub fn tick(&mut self, thread: &Thread) {
    }
}
