/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/config/config.rs
*/

/**
 * Sys modules
 */
use std::sync::atomic::{AtomicBool, AtomicI32, Ordering};

/**
 * Config variables
 */

// Logging
pub static LOGGING: AtomicBool = AtomicBool::new(false);

// Thread
pub static CONCURRENT: AtomicI32 = AtomicI32::new(1);

/**
 * Anteiku ports
 * Default port is 14332
 */
pub static UDP_PORT: AtomicI32 = AtomicI32::new(14332);
pub static TCP_PORT: AtomicI32 = AtomicI32::new(14332);

/**
 * NIC Driver
 */
pub static mut NIC_DRIVER: String = String::new();

pub struct Config {}

impl Config {
    pub fn new() -> Self {
        Self {}
    }

    pub fn set_udp_port(&mut self, port: i32) {
        if port == 0 {
            UDP_PORT.store(14332, Ordering::Relaxed);
        } else {
            UDP_PORT.store(port, Ordering::Relaxed);
        }
    }
    pub fn set_tcp_port(&mut self, port: i32) {
        if port == 0 {
            TCP_PORT.store(14332, Ordering::Relaxed);
        } else {
            TCP_PORT.store(port, Ordering::Relaxed);
        }
    }

    pub fn set_concurrent_thread(&mut self, thread_count: i32) {
        if thread_count == 0 {
            CONCURRENT.store(
                std::thread::available_parallelism().unwrap().get() as i32,
                Ordering::Relaxed,
            );
        } else {
            CONCURRENT.store(thread_count, Ordering::Relaxed);
        }
    }

    pub fn set_logging(&mut self, logging: bool) {
        LOGGING.store(logging, Ordering::Relaxed);
    }

    pub fn set_nic_driver(&mut self, driver: &str) {
        unsafe {
            NIC_DRIVER = driver.to_string();
        }
    }
}
