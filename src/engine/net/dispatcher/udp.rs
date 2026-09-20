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
    pub fn new() -> Self {
        Self {}
    }

    pub fn zcrx(&mut self, thread: &Thread, uring: &mut IoUring) {}
    pub fn zctx(&mut self, thread: &Thread, uring: &mut IoUring) {}
}
