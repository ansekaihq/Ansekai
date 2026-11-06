# Anteiku

Game backend with a web panel.

- `backend`: C++ server on [Kagune](https://github.com/wyrexdev/Kagune)
- `frontend`: Next.js panel

Kagune must be next to this repository, or `KAGUNE_DIR` must point to it.

## Run

```bash
# Backend, listens on 127.0.0.1:4000
cmake -S backend -B backend/build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build backend/build
./backend/build/anteiku

# Frontend, opens on http://localhost:3000
cd frontend
npm install
npm run dev
```

The browser only talks to Next.js, `/api/*` is forwarded to the backend. `ANTEIKU_BACKEND_URL` changes the address of the backend.

## Test

```bash
ctest --test-dir backend/build --output-on-failure
```
