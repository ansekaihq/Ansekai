/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/connection/connection.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "CONNECTION";

/**
 * Connection structure for every req
 */
pub struct Connection {
    conn_id: i64,
}

impl Connection {
    /**
     * Constructors
     */
    pub fn new_as_tcp() -> Self {
        Self { conn_id: 0 }
    }

    pub fn new_as_udp() -> Self {
        Self { conn_id: 0 }
    }

    /**
     *
     */

    /**
     * Close connection according to conn type
     */
    pub fn close(&mut self) {}
}
