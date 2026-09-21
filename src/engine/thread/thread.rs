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
    io,
    os::raw::c_void,
    ptr,
    sync::{
        Arc,
        atomic::{AtomicBool, Ordering},
    },
    thread,
};

use colored::Colorize;
use io_uring::IoUring;
use papaya::HashMap;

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
    closed: Arc<AtomicBool>,

    pub socket_tcp: Socket,
    pub socket_udp: Socket,

    pub connections: HashMap<i32, Arc<Connection>>,

    pub uring: IoUring,

    pub ptr: *mut c_void,
}

impl Thread {
    /**
     * Constructor
     */
    pub fn new() -> Self {
        Self {
            id: None,
            closed: Arc::new(AtomicBool::new(false)),
            socket_tcp: Socket::new_as_listen_tcp(),
            socket_udp: Socket::new_as_listen_udp(),
            connections: HashMap::new(),
            uring: IoUring::new(8).expect(&format!(
                "[{}] Error accourded while setup io uring.",
                _NAME.red()
            )),
            ptr: ptr::null_mut(),
        }
    }

    /**
     * Init ptr and buffer allocation (mmap)
     */
    pub fn init_mmap(&mut self) -> io::Result<()> {
        let size: usize = 8192;

        let mut mmap = engine::unix::mmap::mmap::Mmap::new();
        self.ptr = mmap.init_map(size);

        if self.ptr == libc::MAP_FAILED {
            return Err(io::Error::last_os_error());
        };

        if config::ZCRX.load(Ordering::Relaxed) {
            unsafe {
                self.uring
                    .submitter()
                    .register_buf_ring_with_flags(self.ptr as u64, 1, 0x99, 0)
                    .map_err(|e| io::Error::new(io::ErrorKind::Other, e))
                    .expect(&format!(
                        "[{}] Error accourded while register buf ring to uring.",
                        _NAME.red()
                    ));
            }
        } else {
            let iov = libc::iovec {
                iov_base: self.ptr,
                iov_len: size,
            };

            unsafe {
                self.uring
                    .submitter()
                    .register_buffers(&[iov])
                    .map_err(|e| io::Error::new(io::ErrorKind::Other, e))
                    .expect(&format!(
                        "[{}] Error accourded while register buffers to uring.",
                        _NAME.red()
                    ));
            }
        }

        Ok(())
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
            id = self.id;

            engine::engine::THREAD.with(|cell| {
                let thread_mut: &mut Thread = unsafe { &mut *cell.get() };
                *thread_mut = self;
            });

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

            engine::engine::THREAD.with(|cell| {
                let tbegin: &mut Thread = unsafe { &mut *cell.get() };

                // Mmap
                tbegin.init_mmap();

                // IO Uring
                let mut uring: Uring = Uring::new();
                uring.init(tbegin).expect(&format!(
                    "[{}] Error accourded while initalizing io uring.",
                    _NAME.red()
                ));

                loop {
                    // Close the thread
                    if is_closed.load(Ordering::Relaxed) {
                        break;
                    }
                    let thread_mut = unsafe { &mut *cell.get() };
                    uring.tick(thread_mut);
                }
            });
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
     * Get connection from id
     */
    pub fn get_connection(&mut self, conn_id: i32) -> Arc<Connection> {
        let conn = {
            let guard = self.connections.pin();
            let conn_ref = guard.get(&conn_id).expect(&format!(
                "[{}] Error occurred while taking connection.",
                _NAME
            ));

            conn_ref.clone()
        };

        conn
    }
}

unsafe impl Send for engine::thread::thread::Thread {}
unsafe impl Sync for engine::thread::thread::Thread {}
