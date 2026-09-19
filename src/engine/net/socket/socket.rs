/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/socket/socket.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "SOCKET";

/**
 * Sys modules
 */
use std::{net::TcpListener, os::fd::AsRawFd, sync::atomic::Ordering};
use colored::Colorize;

/**
 * Internal Anteiku modules
 */
use crate::engine::config;

enum SocketType {
    TCP,
    UDP,
}

/**
 * Sokcet Structure
 */
pub struct Socket {
    fd: i64,
    socket_type: SocketType,
}

impl Socket {
    /**
     * Constructors
     */
    pub fn new_as_tcp() -> Self {
        let tcp_listener = TcpListener::bind((
            "0.0.0.0:",
            config::config::TCP_PORT.load(Ordering::Relaxed) as u16,
        ))
        .expect(&format!("[{}] bind error", _NAME.green()).to_string());

        tcp_listener.as_raw_fd();

        Self {
            fd: 0,
            socket_type: SocketType::TCP,
        }
    }

    pub fn new_as_udp() -> Self {
        Self {
            fd: 0,
            socket_type: SocketType::UDP,
        }
    }

    /**
     * Close socket
     */
    pub fn close(&mut self) {}
}
