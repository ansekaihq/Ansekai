/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/dispatcher/dispatcher.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "DISPATCHER";

/**
 * Sys modules
 */
use io_uring::IoUring;

/**
 * Internal Anteiku modules
 */
use crate::engine::{
    net::{
        dispatcher::{tcp::Tcp, udp::Udp},
        socket::socket::{
            Socket,
            SocketType::{self},
        },
    },
    thread::thread::Thread,
};

pub struct Dispatcher {
    pub udp_dispatcher: Udp,
    pub tcp_dispatcher: Tcp,
}

impl Dispatcher {
    /**
     * Constructor
     */
    pub fn new() -> Self {
        Self {
            udp_dispatcher: Udp::new(),
            tcp_dispatcher: Tcp::new(),
        }
    }

    /**
     * Accept TCP, Zero Copy RX UDP
     */
    pub fn accept(&mut self, thread: &mut Thread) {
        self.tcp_dispatcher.accept(thread);
    }

    /**
     * Zero Copy RX
     */
    pub fn zcrx(&mut self, conn_id: i32, socket: &Socket, thread: &Thread) {
        match socket.socket_type {
            SocketType::TCP => {
                let guard = thread.connections.pin();
                let conn = guard
                    .get(&conn_id)
                    .expect(&format!(
                        "[{}] Error accourded while taking connection.",
                        _NAME
                    ))
                    .as_ref();
                self.tcp_dispatcher.zcrx(&conn, thread);
            }

            SocketType::UDP => {
                self.udp_dispatcher.zcrx(thread);
            }
        }
    }

    /**
     * Zero Copy TX
     */
    pub fn zctx(&mut self, socket: &Socket, thread: &Thread, uring: &mut IoUring) {
        match socket.socket_type {
            SocketType::TCP => {
                self.tcp_dispatcher.zctx(thread, uring);
            }

            SocketType::UDP => {
                self.udp_dispatcher.zctx(thread);
            }
        }
    }
}
