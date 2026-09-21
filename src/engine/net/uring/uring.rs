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
use std::{io, sync::atomic::Ordering};

use colored::Colorize;

/**
 * Internal Anteiku modules
 */
use crate::engine::{
    self,
    config::config,
    net::{
        dispatcher::dispatcher::Dispatcher,
        uring::context::context::{Context, State},
    },
    thread::thread::Thread,
};

/**
 * Uring structure
 */
pub struct Uring {
    pub dispatcher: Dispatcher,
}

impl Uring {
    pub fn new() -> Self {
        Self {
            dispatcher: Dispatcher::new(),
        }
    }

    pub fn init(&mut self, thread: &mut Thread) -> io::Result<()> {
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

        let entries: Vec<_> = {
            let (_, _, mut cq) = thread.uring.split();
            cq.collect()
        };

        for cqe in entries {
            let user_data = cqe.user_data();
            let res = cqe.result();
            let context = Context::new().from_data(user_data);

            println!("FD: [{}]", context.fd);

            if res < 0 {
                eprintln!(
                    "io_uring err (ID: {}): {}",
                    user_data,
                    io::Error::from_raw_os_error(-res)
                );
                continue;
            }

            if let Some(state) = context.state {
                match state {
                    State::ACCEPT => {
                        let client_fd = res;
                        println!("New connection accepted! Client FD: {}", client_fd);

                        let conn = self
                            .dispatcher
                            .tcp_dispatcher
                            .create_connection(client_fd, thread)
                            .clone();

                        if config::ZCRX.load(Ordering::Relaxed) {
                            self.dispatcher.zcrx(conn.conn_id, &conn.socket, thread);
                        } else {
                            self.dispatcher
                                .read_fixed(conn.conn_id, &conn.socket, thread);
                        }

                        thread.uring.submit().unwrap();
                    }

                    State::RX => {
                        let bytes_read = res as usize;

                        eprintln!("RX");

                        if bytes_read == 0 {
                            println!("Client close the connection.");
                            continue;
                        }

                        let data: &[u8] = unsafe {
                            std::slice::from_raw_parts(thread.ptr as *const u8, bytes_read)
                        };

                        println!("ReadFixed read byte: {}", bytes_read);

                        if let Ok(text) = std::str::from_utf8(data) {
                            println!("Recv:\n{}", text);
                        }
                    }

                    State::TX => {}
                }
            }
        }
    }
}
