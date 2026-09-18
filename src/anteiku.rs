/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/anteiku.rs
*/
use std::collections::HashMap;
use std::thread;

struct Anteiku {
    pub threads: HashMap<i32, thread::JoinHandle<()>>,
}

impl Anteiku {
    fn init_threads(&mut self, threadCount: i32) {
        for i in 0..threadCount {
            let threadHandle: thread::JoinHandle<()> = thread::spawn(move || {
                println!("Thread initialization success!");
                
                loop 
                {
                    
                }
            });

            self.threads.insert(i, threadHandle);
        }
    }

    fn wait_all(&mut self) {
        for (id, handle) in self.threads.drain()
        {
            if let Err(e) = handle.join()
            {
                eprintln!("Thread {} cannot closed properly!", id);
            } else {
                println!("Thread {} closed with properly!", id);
            }
        }
    }
}

fn main() {
    let mut anteiku: Anteiku = Anteiku {
        threads: HashMap::new(),
    };

    anteiku.init_threads(1);
    anteiku.wait_all();
}
