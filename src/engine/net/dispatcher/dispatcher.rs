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
     * Accept Methods
     * Accept TCP, Zero Copy RX UDP
     */
    pub fn accept(&mut self, thread: &mut Thread) {
        self.tcp_dispatcher.accept(thread);
    }

    /**
     * Recv/Read Methods
     * Zero Copy RX (Recv)
     */
    pub fn zcrx(&mut self, conn_id: i32, socket: &Socket, thread: &mut Thread) {
        match socket.socket_type {
            SocketType::TCP => {
                let conn = thread.get_connection(conn_id);
                self.tcp_dispatcher.zcrx(&conn.as_ref(), thread);
            }

            SocketType::UDP => {
                self.udp_dispatcher.zcrx(thread);
            }
        }
    }

    /**
     * Read Fixed
     */
    pub fn read_fixed(&mut self, conn_id: i32, socket: &Socket, thread: &mut Thread) {
        match socket.socket_type {
            SocketType::TCP => {
                let conn = thread.get_connection(conn_id);
                self.tcp_dispatcher.read_fixed(&conn.as_ref(), thread);
            }

            SocketType::UDP => {}
        }
    }

    /**
     * Write/Send Methods
     * Zero Copy TX (Write)
     */
    pub fn zctx(&mut self, conn_id: i32, socket: &Socket, thread: &mut Thread) {
        match socket.socket_type {
            SocketType::TCP => {
                let conn = thread.get_connection(conn_id);
                self.tcp_dispatcher.zctx(&conn.as_ref(), thread);
            }

            SocketType::UDP => {
                self.udp_dispatcher.zctx(thread);
            }
        }
    }
}
