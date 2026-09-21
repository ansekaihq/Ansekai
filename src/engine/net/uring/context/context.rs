/**
* Copyright EdgeOn, Inc. All Rights Reserved.
* src/engine/net/uring/context/mod.rs
*/

/**
 * Internal Anteiku modules
 */
use crate::engine::thread::thread::Thread;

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

    pub fn new_context(&mut self, fd: i32, state: State) -> u64 {
        let ctx = Box::new(Context {
            fd: fd,
            state: Some(state),
        });
        let ctx_ptr = Box::into_raw(ctx);
        let user_data_u64 = ctx_ptr as u64;

        user_data_u64
    }

    pub fn from_data(&mut self, data: u64) -> Box<Self> {
        let ptr = data as *mut Context;
        unsafe { return Box::from_raw(ptr) }
    }
}
