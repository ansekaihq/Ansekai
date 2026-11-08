# Anteiku

Game backend with a web panel.

- `backend`: C++ server on [Kagune](https://github.com/wyrexdev/Kagune)
- `frontend`: Next.js panel

Kagune and Kakuhou must be next to this repository, or `KAGUNE_DIR` and `KAKUHOU_DIR` must point to them. Kakuhou keeps the files of the Storage module, in `backend/storage` unless `ANTEIKU_STORAGE_PATH` names another folder.

## Setup

PostgreSQL must be running. The backend applies `backend/migrations` when it starts.

```bash
createdb -h localhost -U postgres anteiku
cp backend/.env.example backend/.env
```

### Google login

Google login stays off while `GOOGLE_CLIENT_ID` is empty. Create an OAuth client of type "Web application" in the Google Cloud console, add `http://localhost:3000/api/auth/google/callback` as an authorized redirect URI, then fill `GOOGLE_CLIENT_ID` and `GOOGLE_CLIENT_SECRET` in `backend/.env`.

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

The `e2e` test creates and drops the `anteiku_test` database, it needs a local PostgreSQL that trusts the `postgres` user.
