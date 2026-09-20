/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/uring/context/mod.rs
*/

/**
 * Internal Anteiku modules
 */
use crate::engine::{thread::thread::Thread};

/**
 * State enum
 */
pub enum State {
    ACCEPT,
    RX,
    TX,
}

pub struct Context {
    pub fd: i32,
    pub state: Option<State>,
}

impl Context {
    pub fn new() -> Self {
        Self { fd: 0, state: None }
    }

    pub fn new_context(&mut self, thread: &Thread) -> u64 {
        let ctx = Box::new(Context {
            fd: thread.socket_tcp.fd,
            state: Some(State::ACCEPT),
        });
        let ctx_ptr = Box::into_raw(ctx);
        let user_data_u64 = ctx_ptr as u64;

        user_data_u64
    }
}
