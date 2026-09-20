File Structure
src/<br>
├── engine/<br>
│   ├── config/<br>
│   │   ├── config.rs<br>
│   │   └── mod.rs<br>
│   ├── net/<br>
│   │   ├── connection/<br>
│   │   │   ├── connection.rs<br>
│   │   │   └── mod.rs<br>
│   │   ├── dispatcher/<br>
│   │   │   ├── dispatcher.rs<br>
│   │   │   ├── tcp.rs<br>
│   │   │   ├── udp.rs<br>
│   │   │   └── mod.rs<br>
│   │   ├── socket/<br>
│   │   │   ├── mod.rs<br>
│   │   │   └── socket.rs<br>
│   │   ├── uring/<br>
│   │   │   ├── context/<br>
│   │   │   │   ├── mod.rs<br>
│   │   │   │   └── context.rs<br>
│   │   │   ├── mod.rs<br>
│   │   │   └── uring.rs<br>
│   │   ├── mod.rs<br>
│   │   └── net.rs<br>
│   ├── thread/<br>
│   │   ├── mod.rs<br>
│   │   └── thread.rs<br>
│   ├── engine.rs<br>
│   └── mod.rs<br>
└── anteiku.rs<br>