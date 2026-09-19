/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/socket/socket.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "SOCKET";

use colored::Colorize;
use socket2::{Domain, Type};
/**
 * Sys modules
 */
use std::{os::fd::AsRawFd, sync::atomic::Ordering};

/**
 * Internal Anteiku modules
 */
use crate::engine::config;

pub enum SocketType {
    TCP,
    UDP,
}

/**
 * Sokcet Structure
 */
pub struct Socket {
    pub fd: i32,
    socket_type: SocketType,
    socket: socket2::Socket,
}

impl Socket {
    /**
     * Constructor TCP
     */
    pub fn new_as_tcp() -> Self {
        // Create socket as TCP
        let socket = socket2::Socket::new(Domain::IPV4, Type::STREAM, None).expect(&format!(
            "[{}] - [TCP] Error accourded while creating socket.",
            _NAME.red()
        ));
        let fd: i32 = socket.as_raw_fd();

        // Socket settings (set sock opt)
        socket.set_reuse_address(true).expect(&format!(
            "[{}] - [TCP] Error accourded while reuse address.",
            _NAME.red()
        ));
        socket.set_nonblocking(true).expect(&format!(
            "[{}] - [TCP] Error accourded while non blocking socket.",
            _NAME.red()
        ));

        if config::config::LOGGING.load(Ordering::Relaxed) {
            println!("[{}] - [TCP] Socket successfully bound.", _NAME.green());
        }

        Self {
            fd: fd,
            socket_type: SocketType::TCP,
            socket: socket,
        }
    }

    /**
     * Constructor UDP
     */
    pub fn new_as_udp() -> Self {
        // Create socket as UDP
        let socket = socket2::Socket::new(Domain::IPV4, Type::DGRAM, None).expect(&format!(
            "[{}] - [UDP] Error accourded while creating socket.",
            _NAME.red()
        ));
        let fd: i32 = socket.as_raw_fd();

        // Socket settings (set sock opt)
        socket.set_reuse_address(true).expect(&format!(
            "[{}] - [UDP] Error accourded while reuse address.",
            _NAME.red()
        ));
        socket.set_nonblocking(true).expect(&format!(
            "[{}] - [UDP] Error accourded while non blocking socket.",
            _NAME.red()
        ));

        if config::config::LOGGING.load(Ordering::Relaxed) {
            println!("[{}] - [UDP] Socket successfully bound.", _NAME.green());
        }

        Self {
            fd: fd,
            socket_type: SocketType::UDP,
            socket: socket,
        }
    }
}
