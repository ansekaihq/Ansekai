/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/anteiku.rs
*/

/**
 * Internal Anteiku modules
 */
pub mod engine;

use crate::engine::config::config::Config;
use crate::engine::engine::Engine;

fn main() {
    // Set global variables
    let mut config: Config = Config::new();
    config.set_concurrent_thread(0); // Get cpu thread count
    config.set_logging(false);
    config.set_tcp_port(0); // Default port
    config.set_udp_port(0); // Default port
    config.set_zcrx(true); // Enable IO Uring ZCRX

    let mut engine: Engine = Engine::new();
    engine.init();
}
