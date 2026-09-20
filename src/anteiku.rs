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
use crate::engine::unix::nic::nic::Nic;

fn main() {
    // NIC
    let mut nic: Nic = Nic::new();

    // Set global variables
    let mut config: Config = Config::new();
    config.set_concurrent_thread(0); // Get cpu thread count
    config.set_logging(true);
    config.set_tcp_port(0); // Default port
    config.set_udp_port(0); // Default port

    // Set nic driver
    if let Some(driver) = nic.get_driver() {
        config.set_nic_driver(&driver.to_string());
    }

    let mut engine: Engine = Engine::new();
    engine.init();
}
