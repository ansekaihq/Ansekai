/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/dispatcher/dispatcher.rs
*/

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

pub struct Dispatcher<'dsp> {
    pub uring: &'dsp mut IoUring,
    pub udp_dispatcher: Udp,
    pub tcp_dispatcher: Tcp,
}

impl<'dsp> Dispatcher<'dsp> {
    /**
     * Constructor
     */
    pub fn new(&mut self, uring: &'dsp mut IoUring) -> Self {
        Self {
            uring: uring,
            udp_dispatcher: Udp::new(),
            tcp_dispatcher: Tcp::new(),
        }
    }

    /**
     * Accept TCP, Zero Copy RX UDP
     */
    pub fn accept(&mut self, socket: &Socket, thread: &Thread) {
        match socket.socket_type {
            SocketType::TCP => {
                self.tcp_dispatcher.accept(thread, &mut self.uring);
            }

            SocketType::UDP => {
                // There's no need accept for udp
                self.zcrx(socket, thread);
            }
        }
    }

    /**
     * Zero Copy RX
     */
    pub fn zcrx(&mut self, socket: &Socket, thread: &Thread) {
        match socket.socket_type {
            SocketType::TCP => {
                self.tcp_dispatcher.zcrx(thread, &mut self.uring);
            }

            SocketType::UDP => {
                self.udp_dispatcher.zcrx(thread, &mut self.uring);
            }
        }
    }

    /**
     * Zero Copy TX
     */
    pub fn zctx(&mut self, socket: &Socket, thread: &Thread) {
        match socket.socket_type {
            SocketType::TCP => {
                self.tcp_dispatcher.zctx(thread, &mut self.uring);
            }

            SocketType::UDP => {
                self.udp_dispatcher.zctx(thread, &mut self.uring);
            }
        }
    }
}
