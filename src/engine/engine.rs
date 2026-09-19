/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/engine.rs
*/

/**
 * Sys modules
 */
use std::{
    collections::HashMap,
    sync::{LazyLock, RwLock},
};

/**
 * Internal Anteiku modules
 */
use crate::engine::thread::thread;

/**
 * Threads, all thread objects will be here
 * All thread will reach this map
 */
pub static THREADS: LazyLock<RwLock<HashMap<i32, thread::Thread>>> =
    LazyLock::new(|| RwLock::new(HashMap::new()));

struct Engine {}

impl Engine {
    pub fn new() -> Self {
        Self {}
    }
}
