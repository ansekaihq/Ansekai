/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/dispatcher/dispatcher.rs
*/

/**
 * Sys modules
 */
use io_uring::{IoUring, opcode, types};

/**
 * Internal Anteiku modules
 */
use crate::engine::{
    net::socket::socket::{
        Socket,
        SocketType::{self, UDP},
    },
    thread::thread::Thread,
};

// ===================================
// ============= CONTEXT =============
// ===================================

/**
 * Ctx OpType
 */
pub enum State {
    ACCEPT,
    RX,
    TX,
}

/**
 * Ctx structure
 */
pub struct Context {
    pub fd: i32,
    pub state: State,
}
// ===================================
// ============= CONTEXT =============
// ===================================

pub struct Dispatcher<'a> {
    pub uring: &'a mut IoUring,
}

impl<'a> Dispatcher<'a> {
    pub fn new(uring: &'a mut IoUring) -> Self {
        Self { uring: uring }
    }

    pub fn accept(&mut self, socket: &Socket, thread: &Thread) {
        match socket.socket_type {
            SocketType::TCP => {
                let ctx = Box::new(Context {
                    fd: thread.socket_tcp.fd,
                    state: State::ACCEPT,
                });
                let ctx_ptr = Box::into_raw(ctx);
                let user_data_u64 = ctx_ptr as u64;

                let accept_e = opcode::AcceptMulti::new(types::Fd(thread.socket_tcp.fd))
                    .build()
                    .user_data(user_data_u64);

                unsafe {
                    self.uring.submission().push(&accept_e).expect("SQ full");
                }
            }

            SocketType::UDP => {
                // There's no need accept for udp
                self.zcrx(socket, thread);
                self.uring.submit().unwrap();
            }
        }
    }

    pub fn zcrx(&mut self, socket: &Socket, thread: &Thread) {
        match socket.socket_type {
            SocketType::TCP => {}
            SocketType::UDP => {
                
            }
        }
    }
    pub fn zctx(&mut self) {}
}
