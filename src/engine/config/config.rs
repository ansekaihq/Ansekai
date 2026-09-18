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
pub static logging: AtomicBool = AtomicBool::new(false);