/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/unix/nic/nic.rs
*/

/**
 * Module informations
 */
const _NAME: &str = "NIC";

/**
 * Sys modules
 */
use std::{fs, path::Path};

pub struct Nic {}

impl Nic {
    pub fn new() -> Self {
        Self {}
    }

    pub fn get_driver(&mut self) -> Option<String> {
        let net_path = "/sys/class/net";
        let entries = fs::read_dir(net_path)
            .expect(&format!("[{}] Error accourded on fs::read_dir()", _NAME));

        let mut target_interface = String::new();

        for entry in entries {
            if let Ok(entry) = entry {
                let name = entry.file_name().to_string_lossy().into_owned();

                if name != "lo"
                    && !name.starts_with("docker")
                    && !name.starts_with("veth")
                    && !name.starts_with("br-")
                {
                    let dev_path = format!("{}/{}/device", net_path, name);

                    if Path::new(&dev_path).exists() {
                        let operstate_path = format!("{}/{}/operstate", net_path, name);
                        if let Ok(state) = fs::read_to_string(&operstate_path) {
                            if state.trim() == "up" {
                                target_interface = name;
                                break;
                            }
                        }
                    }
                }
            }
        }

        if target_interface.is_empty() {
            return None;
        }

        let driver_path = format!("/sys/class/net/{}/device/driver", target_interface);
        if let Ok(driver_target) = fs::read_link(&driver_path) {
            if let Some(driver_name) = driver_target.file_name() {
                if let Some(driver) = driver_name.to_str() {
                    return Some(str::to_string(driver));
                }
            }
        }

        None
    }
}
