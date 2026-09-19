/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/socket/socket.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "SOCKET";

use colored::Colorize;
/**
 * Sys modules
 */
use std::{
    net::{TcpListener, UdpSocket},
    os::fd::AsRawFd,
    sync::atomic::Ordering,
};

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
    fd: i32,
    socket_type: SocketType,
}

impl Socket {
    /**
     * Constructors
     */
    pub fn new_as_tcp() -> Self {
        let socket = TcpListener::bind((
            "0.0.0.0:",
            config::config::TCP_PORT.load(Ordering::Relaxed) as u16,
        ))
        .expect(&format!("[{}] - [TCP] Bind error", _NAME.green()).to_string());

        let fd: i32 = socket.as_raw_fd();

        if config::config::LOGGING.load(Ordering::Relaxed) {
            println!("[{}] - [TCP] Socket successfully bound.", _NAME.green());
        }

        Self {
            fd: fd,
            socket_type: SocketType::TCP,
        }
    }

    pub fn new_as_udp() -> Self {
        let socket = UdpSocket::bind((
            "0.0.0.0",
            config::config::TCP_PORT.load(Ordering::Relaxed) as u16,
        ))
        .expect(&format!("[{}] - [UDP] Bind error", _NAME.green()).to_string());

        let fd: i32 = socket.as_raw_fd();

        if config::config::LOGGING.load(Ordering::Relaxed) {
            println!("[{}] - [UDP] Socket successfully bound.", _NAME.green());
        }

        Self {
            fd: fd,
            socket_type: SocketType::UDP,
        }
    }

    /**
     * Close socket
     */
    pub fn close(&mut self) {
        
    }
}
