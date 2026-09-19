/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/anteiku.rs
*/

/**
 * Sys modules
 */
use std::sync::atomic::Ordering;

/**
 * Internal Anteiku modules
 */
pub mod engine;

use crate::engine::config::config;
use crate::engine::engine::Engine;

fn main() {
    // Set global variables
    config::LOGGING.store(true, Ordering::Relaxed); // Logging
    config::CONCURRENT.store(
        std::thread::available_parallelism().unwrap().get() as i32, // Thread count
        Ordering::Relaxed,
    );

    let mut engine: Engine = Engine::new();
    engine.init_workers();
}
