/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/dispatcher/udp.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "UDP DISPATCHER";

/**
 * Sys modules
 */
use io_uring::IoUring;

/**
 * Internal Anteiku modules
 */
use crate::engine::thread::thread::Thread;

pub struct Udp {}

impl Udp {
    /**
     * Constructor
     */
    pub fn new() -> Self {
        Self {}
    }

    /**
     * Recv/Read Methods
     * Zero Copy RX (Recv)
     */
    pub fn zcrx(&mut self, thread: &Thread) {}

    /**
     * Read Fixed
     */
    pub fn read_fixed(&mut self, thread: Thread) {}

    /**
     * Write/Send Methods
     * Zero Copy TX (Write)
     */
    pub fn zctx(&mut self, thread: &Thread) {}
}
