/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/connection/connection.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "CONNECTION";

use std::sync::Arc;

/**
 * Internal Anteiku modules
 */
use crate::engine::{net::socket::socket::Socket, thread::thread::Thread};

/**
 * Connection structure for every req
 */
pub struct Connection {
    pub conn_id: i32,
    pub socket: Socket,
}

impl Connection {
    /**
     * Constructor TCP
     */
    pub fn new_as_tcp() -> Self {
        Self {
            conn_id: 0,
            socket: Socket::new_as_tcp(),
        }
    }

    /**
     * Constructor UDP
     */
    pub fn new_as_udp() -> Self {
        Self {
            conn_id: 0,
            socket: Socket::new_as_udp(),
        }
    }
}