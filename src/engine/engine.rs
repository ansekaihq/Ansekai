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
    collections::HashMap,
    sync::{LazyLock, RwLock, atomic::Ordering},
    thread,
};

/**
 * Internal Anteiku modules
 */
use crate::engine::{config::config, thread::thread::Thread};

/**
 * Threads, all thread objects will be here
 * All thread will reach this map
 */
pub static THREADS: LazyLock<RwLock<HashMap<i32, Thread>>> =
    LazyLock::new(|| RwLock::new(HashMap::new()));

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
            for t in &mut thread_inits {
                t.init(s);
            }
        });
    }
}
