File Structure
src/
├── engine/
│   ├── config/
│   │   ├── config.rs
│   │   └── mod.rs
│   ├── net/
│   │   ├── connection/
│   │   │   ├── connection.rs
│   │   │   └── mod.rs
│   │   ├── dispatcher/
│   │   │   ├── dispatcher.rs
│   │   │   ├── tcp.rs
│   │   │   ├── udp.rs
│   │   │   └── mod.rs
│   │   ├── socket/
│   │   │   ├── mod.rs
│   │   │   └── socket.rs
│   │   ├── uring/
│   │   │   ├── context/
│   │   │   │   ├── mod.rs
│   │   │   │   └── context.rs
│   │   │   ├── mod.rs
│   │   │   └── uring.rs
│   │   ├── mod.rs
│   │   └── net.rs
│   ├── thread/
│   │   ├── mod.rs
│   │   └── thread.rs
│   ├── engine.rs
│   └── mod.rs
└── anteiku.rs