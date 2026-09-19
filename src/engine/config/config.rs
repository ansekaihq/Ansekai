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
pub static LOGGING: AtomicBool = AtomicBool::new(true);
pub static CONCURRENT: AtomicI32 = AtomicI32::new(1);