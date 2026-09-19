/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/net.rs
*/

/**
 * Sys modules
 */
use std::{
    sync::{atomic::Ordering},
    thread,
};

/**
 * Internal Anteiku modules
 */
use crate::engine::{config::config, thread::thread::Thread};

pub struct Net {}

impl Net {
    pub fn new() -> Self {
        Self {}
    }

    pub fn init(&mut self) {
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
