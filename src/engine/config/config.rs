/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/config/config.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "NIC";

/**
 * Sys modules
 */
use std::sync::atomic::{AtomicBool, AtomicI32, Ordering};

use colored::Colorize;

/**
 * Internal Anteiku modules
 */
use crate::engine::unix::nic::nic::Nic;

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
pub static ZCRX: AtomicBool = AtomicBool::new(false);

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

    pub fn set_zcrx(&mut self, zcrx: bool) {
        let mut nic: Nic = Nic::new();

        if zcrx == false {
            ZCRX.store(false, Ordering::Relaxed);
            return;
        }

        if let Some(driver) = nic.get_driver() {
            eprint!("{}", driver);

            if driver == "mlx5_core" || driver == "ice" || driver == "nfp" || driver == "bnxt_en" {
                ZCRX.store(true, Ordering::Relaxed);
                eprintln!("[{}] ZCRX successfully enabled!", _NAME.green());
            } else {
                ZCRX.store(false, Ordering::Relaxed);
                eprintln!("[{}] NIC Driver is not supported!", _NAME.red());
            }
        } else {
            eprintln!("[{}] ZCRX cannot be run on Virtual Machines or Docker Instances!", _NAME.red());
        }
    }
}
