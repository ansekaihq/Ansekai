mod database;

use database::Database;
use serde_json::json;
use std::collections::HashMap;

#[no_mangle]
pub extern "C" fn Execute(db: *mut Database) {
    Database::Write(
        db,
        "anteiku.test_table",
        json!({
            "id": "RAW:3ccbb4db-769b-4b65-a614-58ca2cfe3b3d",
            "created_at": "2026-10-18T17:59:55.398Z",
            "name": "TEST"
        }),
    );
}
