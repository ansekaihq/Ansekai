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
use std::{net::SocketAddr, os::fd::AsRawFd, sync::atomic::Ordering};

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
    pub socket_type: SocketType,
    pub socket: Option<socket2::Socket>,
}

impl Socket {
    /**
     * Constructor TCP
     */
    pub fn new_as_listen_tcp() -> Self {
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

        socket.set_reuse_port(true).expect(&format!(
            "[{}] - [TCP] Error occurred while reuse port.",
            _NAME.red()
        ));

        socket.set_nonblocking(true).expect(&format!(
            "[{}] - [TCP] Error accourded while non blocking socket.",
            _NAME.red()
        ));

        let addr: SocketAddr = format!(
            "127.0.0.1:{}",
            config::config::TCP_PORT.load(Ordering::Relaxed)
        )
        .parse()
        .unwrap();
        socket.bind(&addr.into()).expect(&format!(
            "[{}] - [TCP] Port {} cannot bound.",
            _NAME.red(),
            config::config::TCP_PORT.load(Ordering::Relaxed)
        ));

        socket
            .listen(128)
            .expect(&format!("[{}] - [TCP] Cannot listen.", _NAME.red()));

        if config::config::LOGGING.load(Ordering::Relaxed) {
            println!("[{}] - [TCP] Socket successfully bound.", _NAME.green());
        }

        Self {
            fd: fd,
            socket_type: SocketType::TCP,
            socket: Some(socket),
        }
    }

    /**
     * Constructor UDP
     */
    pub fn new_as_listen_udp() -> Self {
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

        socket.set_reuse_port(true).expect(&format!(
            "[{}] - [UDP] Error occurred while reuse port.",
            _NAME.red()
        ));

        socket.set_nonblocking(true).expect(&format!(
            "[{}] - [UDP] Error accourded while non blocking socket.",
            _NAME.red()
        ));

        let addr: SocketAddr = format!(
            "127.0.0.1:{}",
            config::config::UDP_PORT.load(Ordering::Relaxed)
        )
        .parse()
        .unwrap();
        socket.bind(&addr.into()).expect(&format!(
            "[{}] - [UDP] Port {} cannot bound.",
            _NAME.red(),
            config::config::UDP_PORT.load(Ordering::Relaxed)
        ));

        if config::config::LOGGING.load(Ordering::Relaxed) {
            println!("[{}] - [UDP] Socket successfully bound.", _NAME.green());
        }

        Self {
            fd: fd,
            socket_type: SocketType::UDP,
            socket: Some(socket),
        }
    }

    /**
     * Constructor for client UDP
     */
    pub fn new_as_udp() -> Self {
        Self {
            fd: 0,
            socket_type: SocketType::UDP,
            socket: None,
        }
    }

    /**
     * Constructor for client TCP
     */
    pub fn new_as_tcp() -> Self {
        Self {
            fd: 0,
            socket_type: SocketType::TCP,
            socket: None,
        }
    }
}
