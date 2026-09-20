/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/engine.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "ENGINE";

/**
 * Sys modules
 */
use std::cell::UnsafeCell;

/**
 * Internal Anteiku modules
 */
use crate::engine::{net::net::Net, thread::thread::Thread};

// Thread
thread_local! {
    pub static THREAD: UnsafeCell<Thread> = UnsafeCell::new(Thread::new());
}

/**
 * Engine structure
 */
pub struct Engine {}

impl Engine {
    /**
     * Constructor
     */
    pub fn new() -> Self {
        Self {}
    }

    /**
     * Init engine, and init all threads
     */
    pub fn init(&mut self) {
        let mut net: Net = Net::new();
        net.init();
    }
}
