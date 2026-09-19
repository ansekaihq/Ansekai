/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/config/config.rs
*/

/**
 * Sys modules
 */
use std::sync::atomic::{AtomicBool, AtomicI32};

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
