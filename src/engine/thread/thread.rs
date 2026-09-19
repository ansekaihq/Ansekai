/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/thread/thread.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "THREAD";

/**
 * Sys modules
 */
use std::{sync::atomic::Ordering, thread};

use colored::Colorize;

/**
 * Internal Anteiku modules
 */
use crate::engine::{self, config::config};

/**
 * Thread structure
 * Thread object can clonning and can writeable to terminal
 */
#[derive(Debug, Clone)]
pub struct Thread {
    id: Option<thread::ThreadId>,
    index: Option<i32>,
    closed: Option<bool>,
}

impl Thread {
    /**
     * Constructor
     */
    pub fn new() -> Self {
        Self {
            id: None,
            index: None,
            closed: Some(false),
        }
    }

    /**
     * Init thread
     */
    pub fn init<'scope, 'env>(&'scope mut self, s: &'scope thread::Scope<'scope, 'env>) {
        s.spawn(|| {
            // threads_writer lock will live in this block
            {
                // Threads map writer
                let mut threads_writer = engine::engine::THREADS.write().unwrap();

                // Set indis and id values for current thread
                self.id = Some(thread::current().id());
                self.index = Some((threads_writer.len() as i32) + 1);

                if let Some(index) = self.index {
                    threads_writer.insert(index, self.clone());
                } else {
                    if config::LOGGING.load(Ordering::Relaxed) {
                        if let Some(id) = self.id {
                            eprintln!("[{}] - [{:?}] Index is not valid. Accourded!", _NAME.green(), id);
                        } else {
                            eprintln!("[{}] Some thread's id is not valid. Accourded!", _NAME.green());
                        }
                    }
                }
            }

            if config::LOGGING.load(Ordering::Relaxed) {
                if let Some(id) = self.id {
                    println!("[{}] - [{:?}] Intialized.", _NAME.green(), id);
                } else {
                    eprintln!("[{}] Some thread's id is not valid. Accourded!", _NAME.green());
                }
            }

            loop {
                if let Some(closed) = self.closed {
                    if closed {
                        break;
                    }
                }
            }
        });
    }

    /**
     * Close thread
     */
    pub fn close(&mut self) {
        if let Some(closed) = self.closed {
            if closed {
                if config::LOGGING.load(Ordering::Relaxed) {
                    if let Some(id) = self.id {
                        eprint!("[{}] - [{:?}] Thread already closed!", _NAME.green(), id);
                    } else {
                        eprintln!("[{}] Some thread's id is not valid. Accourded!", _NAME.green());
                    }
                }
            } else {
                self.closed = Some(true);
            }
        }
    }

    /**
     * Get thread id as thread::ThreadId
     */
    pub fn get_thread_id(&mut self) -> Option<thread::ThreadId> {
        self.id
    }

    /**
     * Get thread's index at the hash map
     */
    pub fn get_thread_index(&mut self) -> Option<i32> {
        self.index
    }
}
