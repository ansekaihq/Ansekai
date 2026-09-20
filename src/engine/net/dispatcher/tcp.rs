/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/dispatcher/tcp.rs
*/

/**
 * Sys modules
 */
use io_uring::{IoUring, opcode, types};

/**
 * Internal Anteiku modules
 */
use crate::engine::{
    net::{
        connection::connection::Connection, socket::socket::SocketType,
        uring::context::context::Context,
    },
    thread::thread::Thread,
};

pub struct Tcp {
    pub ctx: Context,
}

impl Tcp {
    pub fn new() -> Self {
        Self {
            ctx: Context::new(),
        }
    }

    /**
     * IO Uring Pipelines
     * Accept TCP
     */
    pub fn accept(&mut self, thread: &Thread, uring: &mut IoUring) {
        let data = self.ctx.new_context(&thread);

        let accept_e = opcode::AcceptMulti::new(types::Fd(thread.socket_tcp.fd))
            .build()
            .user_data(data);

        unsafe {
            uring.submission().push(&accept_e).expect("[{}]");
        }
    }

    /**
     * Zero Copy RX
     */
    pub fn zcrx(&mut self, thread: &Thread, uring: &mut IoUring) {}

    /**
     * Zero Copy TX
     */
    pub fn zctx(&mut self, thread: &Thread, uring: &mut IoUring) {}

    pub fn create_connection(&mut self, fd: i32) -> Connection {
        let mut conn: Connection = Connection::new_as_tcp();

        // Sub socket
        conn.socket.socket_type = SocketType::TCP;
        conn.socket.fd = fd;

        // Conn
        conn.conn_id = fd;

        return conn;
    }
}
