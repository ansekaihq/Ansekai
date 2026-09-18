/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/thread/thread.rs
*/

/**
 * Sys modules
 */
use std::{sync::atomic::Ordering, thread};

/**
 * Internal Anteiku modules
 */
use crate::engine::config::config;

/**
 * Thread structure
 */
struct Thread {
    id: Option<thread::ThreadId>,
}

impl Thread {
    /**
     * Init thread
     */
    fn init(&mut self) {
        thread::scope(|s| {
            s.spawn(|| {
                self.id = Some(thread::current().id());

                if config::logging.load(Ordering::Relaxed) {
                    println!("[{}] Intialized.", format!("{:?}", self.id));
                }
            });
        });
    }

    /**
     * Close thread
     */
    fn close(&mut self) {}

    /**
     * Get thread id as thread::ThreadId
     */
    fn get_thread_id(&mut self) -> Option<thread::ThreadId> {
        self.id
    }
}
