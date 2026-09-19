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
use std::sync::LazyLock;

use papaya::HashMap;

/**
 * Internal Anteiku modules
 */
use crate::engine::{net::net::Net, thread::thread::Thread};

/**
 * Threads, all thread objects will be here
 * All thread will reach this map
 */
pub static THREADS: LazyLock<HashMap<i32, Thread>> = LazyLock::new(|| HashMap::new());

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
