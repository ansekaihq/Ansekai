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
        atomic::{AtomicBool, AtomicI32, Ordering},
    },
    thread,
};

use colored::Colorize;
use papaya::{HashMap, HashMapBuilder};

/**
 * Internal Anteiku modules
 */
use crate::engine::{
    self,
    config::config,
    net::{connection::connection::Connection, socket::socket::Socket, uring::uring::Uring},
};

/**
 * Thread structure
 * Thread object can clonning and can writeable to terminal
 */
pub struct Thread {
    id: Option<thread::ThreadId>,
    index: Arc<AtomicI32>,
    closed: Arc<AtomicBool>,
    pub socket_tcp: Socket,
    pub socket_udp: Socket,
    pub connections: HashMap<i64, Arc<Connection>>,
}

impl Thread {
    /**
     * Constructor
     */
    pub fn new() -> Self {
        Self {
            id: None,
            index: Arc::new(AtomicI32::new(0)),
            closed: Arc::new(AtomicBool::new(false)),
            socket_tcp: Socket::new_as_tcp(),
            socket_udp: Socket::new_as_udp(),
            connections: HashMap::new(),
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
            let index = Arc::clone(&self.index);

            // Set indis and id values for current thread
            self.id = Some(thread::current().id());
            self.index.store(
                (engine::engine::THREADS.len() as i32) + 1,
                Ordering::Relaxed,
            );

            // index = self.index;
            id = self.id;

            engine::engine::THREADS
                .pin()
                .insert(index.load(Ordering::Relaxed), self);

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

            let guard = engine::engine::THREADS.pin();
            let thread_ref = guard
                .get(&index.load(Ordering::Relaxed))
                .expect(&format!("[{}] Thread cannot found.", _NAME.red()));

            // IO Uring
            let mut uring: Uring = Uring::new();
            uring.init(thread_ref).expect(&format!(
                "[{}] Error accourded while initalizing io uring.",
                _NAME.red()
            ));

            loop {
                // Close the thread
                if is_closed.load(Ordering::Relaxed) {
                    break;
                }

                // IO Uring Loop
                uring.tick(thread_ref);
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
    pub fn get_thread_index(&mut self) -> i32 {
        self.index.load(Ordering::Relaxed)
    }
}
