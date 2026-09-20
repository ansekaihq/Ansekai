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
use io_uring::{IoUring, opcode, types};
use std::{
    alloc::{Layout, alloc, dealloc},
    ffi::c_void,
    io,
    ptr::{self, null},
};

use colored::Colorize;

/**
 * Internal Anteiku modules
 */
use crate::engine::{self, thread::thread::Thread};

/**
 * Uring structure
 */
pub struct Uring {
    uring: IoUring,
    pub ptr: *mut c_void,
}

impl Uring {
    pub fn new() -> Self {
        Self {
            uring: IoUring::new(8).expect(&format!(
                "[{}] Error accourded while setup io uring.",
                _NAME.red()
            )),
            ptr: ptr::null_mut(),
        }
    }

    pub fn init(&mut self, thread: &Thread) -> io::Result<()> {
        let size: usize = 8192;

        let mut mmap = engine::unix::mmap::mmap::Mmap::new();
        self.ptr = mmap.init_map(size);

        if self.ptr == libc::MAP_FAILED {
            return Err(io::Error::last_os_error());
        };

        unsafe {
            self.uring
                .submitter()
                .register_buf_ring_with_flags(
                    self.ptr as u64,
                    1,
                    0x99,
                    0, // flags (varsayılan için 0)
                )
                .map_err(|e| io::Error::new(io::ErrorKind::Other, e))
                .expect(&format!(
                    "[{}] Error accourded while register buf ring to uring.",
                    _NAME.red()
                ));
        }

        println!(
            "[{}] Uring buffer ring allocated for thread [{:?}].",
            _NAME.bright_blue(),
            std::thread::current().id()
        );

        let accept_e = opcode::AcceptMulti::new(types::Fd(thread.socket_tcp.fd))
            .build()
            .user_data(0x77);

        unsafe {
            self.uring.submission().push(&accept_e).expect("SQ full");
        }

        Ok(())
    }

    pub fn tick(&mut self, thread: &Thread) {
        self.uring.submit_and_wait(1).expect("A");

        let (submitter, mut sq, mut cq) = self.uring.split();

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

                // RecvZc opcode'unu doğrudan client_fd ve uzunluk ile oluşturuyoruz.
                let recv_zc_e = opcode::RecvZc::new(types::Fd(client_fd), 8192)
                    .build()
                    .user_data(0x88);

                unsafe {
                    sq.push(&recv_zc_e).expect("SQ full");
                }
            } else if user_data == 0x88 {
                let bytes_read = res as usize;

                if bytes_read == 0 {
                    println!("Client close the connection.");
                    continue;
                }

                // RecvZc tamamlandığında sıfır kopya gelen veri,
                // kernel zcrx ring yapısı üzerinden sunulur.
                let data: &[u8] =
                    unsafe { std::slice::from_raw_parts(self.ptr as *const u8, bytes_read) };

                println!("RecvZc read byte: {}", bytes_read);

                if let Ok(text) = std::str::from_utf8(data) {
                    println!("Recv:\n{}", text);
                }
            }
        }
    }
}
