/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/config/config.rs
*/

/**
 * Sys modules
 */
use std::sync::atomic::AtomicBool;

/**
 * Config variables
 */

// Logging
pub static LOGGING: AtomicBool = AtomicBool::new(true);
