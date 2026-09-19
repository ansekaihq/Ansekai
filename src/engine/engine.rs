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
use std::{
    sync::{LazyLock, atomic::Ordering},
    thread,
};

use papaya::HashMap;

/**
 * Internal Anteiku modules
 */
use crate::engine::{config::config, thread::thread::Thread};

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
    pub fn init_workers(&mut self) {
        let mut thread_inits: Vec<Thread> = Vec::new();

        for _ in 0..config::CONCURRENT.load(Ordering::Relaxed) {
            let thread: Thread = Thread::new();
            thread_inits.push(thread);
        }

        thread::scope(|s| {
            for t in thread_inits {
                t.init(s);
            }
        });
    }
}
