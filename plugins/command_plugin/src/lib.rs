mod database;

use database::Database;

#[no_mangle]
pub extern "C" fn Execute(db: *mut Database) {
    Database::Write(db);
}
