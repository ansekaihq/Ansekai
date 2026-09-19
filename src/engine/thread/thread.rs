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
use std::{
    net::{TcpListener, UdpSocket},
    sync::{
        Arc,
        atomic::{AtomicBool, Ordering},
    },
    thread,
};

use colored::Colorize;

/**
 * Internal Anteiku modules
 */
use crate::engine::{
    self,
    config::config,
    net::{socket::socket::Socket, uring::uring::Uring},
};

/**
 * Thread structure
 * Thread object can clonning and can writeable to terminal
 */
pub struct Thread {
    id: Option<thread::ThreadId>,
    index: Option<i32>,
    closed: Arc<AtomicBool>,
    socket_tcp: Socket,
    socket_udp: Socket,
}

impl Thread {
    /**
     * Constructor
     */
    pub fn new() -> Self {
        Self {
            id: None,
            index: None,
            closed: Arc::new(AtomicBool::new(false)),
            socket_tcp: Socket::new_as_tcp(),
            socket_udp: Socket::new_as_udp(),
        }
    }

    /**
     * Init thread
     */
    pub fn init<'scope, 'env>(mut self, s: &'scope thread::Scope<'scope, 'env>) {
        s.spawn(|| {
            // let index: Option<i32>;
            let id: Option<thread::ThreadId>;
            let is_closed = Arc::clone(&self.closed);

            // Set indis and id values for current thread
            self.id = Some(thread::current().id());
            self.index = Some((engine::engine::THREADS.len() as i32) + 1);

            // index = self.index;
            id = self.id;

            if let Some(index) = self.index {
                engine::engine::THREADS.pin().insert(index, self);
            } else {
                if config::LOGGING.load(Ordering::Relaxed) {
                    if let Some(id) = &self.id {
                        eprintln!(
                            "[{}] - [{:?}] Index is not valid. Accourded!",
                            _NAME.green(),
                            id
                        );
                    } else {
                        eprintln!(
                            "[{}] Some thread's id is not valid. Accourded!",
                            _NAME.green()
                        );
                    }
                }
            }

            if config::LOGGING.load(Ordering::Relaxed) {
                if let Some(id) = id {
                    println!("[{}] - [{:?}] Intialized.", _NAME.green(), id);
                } else {
                    eprintln!(
                        "[{}] Some thread's id is not valid. Accourded!",
                        _NAME.green()
                    );
                }
            }

            let mut uring: Uring = Uring::new();
            uring.init().expect("msg");

            loop {
                if is_closed.load(Ordering::Relaxed) {
                    break;
                }
            }
        });
    }

    /**
     * Close thread
     */
    pub fn close(&mut self) {
        self.closed.store(true, Ordering::Relaxed);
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
