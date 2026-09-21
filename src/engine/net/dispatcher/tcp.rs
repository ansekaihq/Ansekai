/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/dispatcher/tcp.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "TCP DISPATCHER";

use std::sync::Arc;

use colored::Colorize;
/**
 * Sys modules
 */
use io_uring::{opcode, types};

/**
 * Internal Anteiku modules
 */
use crate::engine::{
    net::{
        connection::connection::Connection,
        socket::socket::SocketType,
        uring::context::context::{Context, State},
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
     * Accept Methods
     * IO Uring Pipelines
     */
    pub fn accept(&mut self, thread: &mut Thread) {
        let data = self.ctx.new_context(thread.socket_tcp.fd, State::ACCEPT);

        let accept_e = opcode::AcceptMulti::new(types::Fd(thread.socket_tcp.fd))
            .build()
            .user_data(data);

        unsafe {
            thread.uring.submission().push(&accept_e).expect(&format!(
                "[{}] Error accourded while pushing sqe to submission.",
                _NAME
            ));
        }
    }

    /**
     * Read Methods
     * Zero Copy RX (Recv)
     */
    pub fn zcrx(&mut self, conn: &Connection, thread: &mut Thread) {
        let data = self.ctx.new_context(conn.socket.fd, State::RX);
        let recv_zc_e = opcode::RecvZc::new(types::Fd(conn.socket.fd), 1)
            .build()
            .user_data(data);

        unsafe {
            thread.uring.submission().push(&recv_zc_e).unwrap();
        }
    }

    /**
     * Read Fixed
     */
    pub fn read_fixed(&mut self, conn: &Connection, thread: &mut Thread) {
        let data = self.ctx.new_context(conn.socket.fd, State::RX);
        let read_fixed_e =
            opcode::ReadFixed::new(types::Fd(conn.socket.fd), thread.ptr as *mut u8, 8192, 0)
                .build()
                .user_data(data);

        unsafe {
            thread.uring.submission().push(&read_fixed_e).unwrap();
        }
    }

    /**
     * Send/Write Methods
     * Zero Copy TX (Write)
     */
    pub fn zctx(&mut self, conn: &Connection, thread: &mut Thread) {
        let data = self.ctx.new_context(conn.socket.fd, State::TX);

        let buf = b"HTTP/1.1 200 OK\r\n\
            Content-Type: text/plain; charset=utf-8\r\n\
            Content-Length: 12\r\n\
            Connection: keep-alive\r\n\r\n\
            Hello World!";

        let len = buf.len() as u32;

        let sendzc_e = opcode::SendZc::new(types::Fd(conn.socket.fd), buf.as_ptr(), len).build().user_data(data);

        unsafe {
            thread.uring.submission().push(&sendzc_e).unwrap();
        }
    }

    pub fn create_connection(&mut self, fd: i32, thread: &mut Thread) -> Arc<Connection> {
        let mut conn: Connection = Connection::new_as_tcp();

        // Sub socket
        conn.socket.socket_type = SocketType::TCP;
        conn.socket.fd = fd;

        // Conn
        conn.conn_id = fd;

        // Push to thread connections map
        thread.connections.pin().insert(fd, Arc::new(conn));

        let c = thread
            .connections
            .pin()
            .get(&fd)
            .expect(&format!(
                "[{}] Error accourded while get the connection!",
                _NAME.red()
            ))
            .clone();
        return c;
    }
}
