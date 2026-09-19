use std::thread;

/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/anteiku.rs
*/
mod engine;

fn main() {
    let mut thread_inits: Vec<engine::thread::thread::Thread> = Vec::new();

    for _ in 0..20 {
        let t: engine::thread::thread::Thread = engine::thread::thread::Thread::new();
        thread_inits.push(t);
    }

    thread::scope(|s| {
        for t in &mut thread_inits {
            t.init(s);
        }
    });
}
