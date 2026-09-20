/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/uring/uring.rs
*/

/** Module informations
 */
const _NAME: &str = "URING";

/**
 * Sys modules
 */
use io_uring::{opcode, types};
use std::{
    ffi::c_void,
    io,
    ptr::{self},
    sync::atomic::Ordering,
};

use colored::Colorize;

/**
 * Internal Anteiku modules
 */
use crate::engine::{
    self, config::config, net::dispatcher::dispatcher::Dispatcher, thread::thread::Thread,
};

/**
 * Uring structure
 */
pub struct Uring {
    pub ptr: *mut c_void,
    pub dispatcher: Dispatcher,
}

impl Uring {
    pub fn new() -> Self {
        Self {
            ptr: ptr::null_mut(),
            dispatcher: Dispatcher::new(),
        }
    }

    pub fn init(&mut self, thread: &mut Thread) -> io::Result<()> {
        let size: usize = 8192;

        let mut mmap = engine::unix::mmap::mmap::Mmap::new();
        self.ptr = mmap.init_map(size);

        if self.ptr == libc::MAP_FAILED {
            return Err(io::Error::last_os_error());
        };

        if config::ZCRX.load(Ordering::Relaxed) {
            unsafe {
                thread
                    .uring
                    .submitter()
                    .register_buf_ring_with_flags(self.ptr as u64, 1, 0x99, 0)
                    .map_err(|e| io::Error::new(io::ErrorKind::Other, e))
                    .expect(&format!(
                        "[{}] Error accourded while register buf ring to uring.",
                        _NAME.red()
                    ));
            }
        } else {
            let iov = libc::iovec {
                iov_base: self.ptr,
                iov_len: size,
            };

            unsafe {
                thread
                    .uring
                    .submitter()
                    .register_buffers(&[iov])
                    .map_err(|e| io::Error::new(io::ErrorKind::Other, e))
                    .expect(&format!(
                        "[{}] Error accourded while register buffers to uring.",
                        _NAME.red()
                    ));
            }
        }

        if config::LOGGING.load(Ordering::Relaxed) {
            println!(
                "[{}] Uring buffer ring allocated for thread [{:?}].",
                _NAME.bright_blue(),
                std::thread::current().id()
            );
        }

        self.dispatcher.accept(thread);
        thread.uring.submit().unwrap();

        Ok(())
    }

    pub fn tick(&mut self, thread: &mut Thread) {
        thread.uring.submit_and_wait(1).expect("A");

        let (submitter, mut sq, mut cq) = thread.uring.split();

        while let Some(cqe) = cq.next() {
            let user_data = cqe.user_data();
            let res = cqe.result();

            println!("FD: [{}]", res);

            if res < 0 {
                eprintln!(
                    "io_uring err (ID: {}): {}",
                    user_data,
                    io::Error::from_raw_os_error(-res)
                );
                continue;
            }

            if user_data == 0x77 {
                let client_fd = res;
                println!("New connection accepted! Client FD: {}", client_fd);

                if config::ZCRX.load(Ordering::Relaxed) {
                    let recv_zc_e = opcode::RecvZc::new(types::Fd(client_fd), 8192)
                        .build()
                        .user_data(0x88);

                    unsafe {
                        sq.push(&recv_zc_e).expect("SQ full");
                    }
                } else {
                    let read_fixed_e =
                        opcode::ReadFixed::new(types::Fd(client_fd), self.ptr as *mut u8, 8192, 0)
                            .build()
                            .user_data(0x88);

                    unsafe {
                        sq.push(&read_fixed_e).expect("SQ full");
                    }
                }
            } else if user_data == 0x88 {
                let bytes_read = res as usize;

                if bytes_read == 0 {
                    println!("Client close the connection.");
                    continue;
                }

                let data: &[u8] =
                    unsafe { std::slice::from_raw_parts(self.ptr as *const u8, bytes_read) };

                println!("ReadFixed read byte: {}", bytes_read);

                if let Ok(text) = std::str::from_utf8(data) {
                    println!("Recv:\n{}", text);
                }
            }
        }
    }
}
