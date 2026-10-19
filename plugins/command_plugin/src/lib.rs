mod database;

use database::Database;
use serde_json::json;

#[no_mangle]
#[allow(non_snake_case)]
pub extern "C" fn Execute(Database: &Database) {
    Database.Delete(
        "anteiku.test_table",
        json!({
            "id": "RAW:3ccbb4db-769b-4b65-a614-58ca2cfe3b3d"
        }),
    );

    Database.Write(
        "anteiku.test_table",
        json!({
            "id": "RAW:3ccbb4db-769b-4b65-a614-58ca2cfe3b3d",
            "created_at": "2026-10-18T17:59:55.398Z",
            "name": "TEST"
        }),
    );

    Database.Update(
        "anteiku.test_table",
        json!({
            "name": "Wyrex"
        }),
        json!({
            "id": "RAW:3ccbb4db-769b-4b65-a614-58ca2cfe3b3d",
            "created_at": "2026-10-18T17:59:55.398Z"
        }),
    );

    let rows = Database.Read("anteiku.test_table", json!({}));

    println!("[Rust Plugin] Read rows count: {}", rows.len());
    for row in &rows {
        println!("[Rust Plugin] Row: {}", row);
    }
}
