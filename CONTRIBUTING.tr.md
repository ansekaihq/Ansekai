# Ansekai deposuna katkı

İngilizce: [CONTRIBUTING.md](CONTRIBUTING.md). Yardımın için teşekkürler.

Bu depo oyun arka ucu sunucusu (Tsunagi ve Kura ile C++), Next.js paneli, komut satırı aracı, kurulum betikleri ve docs klasörü. SDK depoları `SDKs/` altında kendi iç içe depoları olarak durur.

İlk pull request'inde [Katkı Lisans Sözleşmesi](CLA.md) bir kez imzalanır; pull request'e şunu yaz: `I have read the CLA in CLA.md and I agree to it for this and my future contributions.` Bir şirket adına katkıyı, şirket adına imza atabilecek biri şirketin adıyla imzalar. Güvenlik sorunlarını özel olarak bildir, bkz. [SECURITY.md](SECURITY.md).

## Kurulum

Tsunagi ve Kura, CI'daki gibi Ansekai'nin yanında durur (`../Tsunagi`, `../Kura`). C++23 destekli derleyici (clang++), CMake, Ninja, OpenSSL 3.5, liburing, libpq, libcurl, zlib, Node 24 ve `postgres` kullanıcısına güvenen yerel bir PostgreSQL gerekir. Kitaplıkların tam sürümleri `deploy/install.sh` içindedir, CI Debian 13 içinde derler; hızlı başlangıç README'de.

## Derleme

```sh
cmake -S backend -B backend/build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build backend/build
cd frontend && npm ci && ANSEKAI_FRONTEND_SECRET=... npm run dev   # the panel
```

## Test

```sh
python3 backend/tests/e2e backend/build/ansekai            # every end to end test (creates and drops ansekai_test)
python3 backend/tests/e2e backend/build/ansekai rooms      # one suite or one test by name
python3 backend/tests/e2e backend/build/ansekai group:rooms # one of the groups CI plays beside each other
E2E_SLOT=1 python3 backend/tests/e2e backend/build/ansekai # beside another run, with ports and databases of its own
cd frontend && npx next typegen && npx tsc --noEmit -p . && npx eslint . && npm test
```
Sanitizer builds (`ANSEKAI_FUZZ`, ThreadSanitizer, AddressSanitizer) and the fuzzers run in CI through `.github/scripts/backend-ci.sh e2e|tsan|asan|fuzz`. Some tests need a ScyllaDB, the e2e header in `backend/tests/e2e/__main__.py` says how to start the container. `E2E_NO_SCYLLA=1` runs the others without one.

## Kod stili

C++ Google C++ Style Guide'ı projenin adlandırmasıyla izler: tipler `PascalCase`, fonksiyon ve değişkenler `snake_case`, üyeler sonda `_`, sabitler `k` + `PascalCase`, `enum class` değerleri `PascalCase`, namespace küçük harf. Tam tablo [Tsunagi](https://github.com/ansekaihq/Tsunagi) deposundaki `me/STYLE.MD` içinde (Ansekai'nin kendi `me/` klasörü yok). Başlıklar yalnızca gerekeni include eder, kalanı `.cpp`'ye gider. Yorumlar nedenini söyleyen düz İngilizce cümlelerdir. Panel TypeScript'tir, `eslint` ve `tsc` geçmelidir; kırıcı değişiklikli bir Next.js kullanır, kod yazmadan önce `frontend/AGENTS.md` ve `node_modules/next/dist/docs/` okunur.

## Yeni özellik nasıl eklenir

Sunucu kodu `backend/src/<modül>` altındaki modüle gider (başlık `backend/include/ansekai/<modül>`), şema değişikliği `backend/migrations` içinde yeni bir dosyadır (var olanı asla düzenleme, sıradaki numarayı kullan), yeni bir tablo ayrıca `backend/src/office/tables.cpp` içinde kimin olduğunu ve nesinin değişiklik kaydına girdiğini söyleyen bir satır ister, panel sayfası `frontend/src/app` altına girer. Oyuncunun veya geliştiricinin gördüğü her şey için `backend/tests/e2e` içine uçtan uca test ve adını `groups.py` içinde bir gruba, saf mantık için yanına birim test ekle. Admin tarafının bir POST route'unun `backend/src/site/critical.cpp` tablosunda da bir satırı olmalıdır, kritikse sözleriyle birlikte, panel de onu `useAdmin()` ile çağırır: biri olmadan sunucu başlamaz, diğeri olmadan `npm test` başarısız olur. Tel biçimi değişirse Docs deposundaki sayfayı ve SDK'ları güncelle.

## Commit mesajları

geçmiş zaman, küçük harf, `tür: yapılan iş`; türler `feat`, `fix`, `docs`, `build`, `refactor`, `test`, `perf`, `ci`, `chore`. Örnek: `fix: closed sockets with queued operations through the ring`. Çoğu commit nedenini virgülden sonra söyler. Commit mesajları İngilizce yazılır. Mesajı İngilizce yaz. Değişikliğini küçük adımlarla commit et, her commit'te tek fikir olsun.

## Pull request kontrol listesi

- [ ] Derleniyor ve yukarıdaki testler geçiyor (yeni davranış veya düzeltme için test ekle).
- [ ] Yukarıdaki stil kurallarına uyuldu, başlıklar ve dosyalar yalnızca gerekeni include ediyor.
- [ ] Changelog'da `Unreleased` altına bir satır eklendi.
- [ ] Değiştirdiğin modülün rehber sayfası güncellendi (aşağıya bak).
- [ ] Hiçbir sürüm numarası değişmedi, etiket atılmadı.
- [ ] Güvenlik etkisi düşünüldü, bkz. [THREAT_MODEL.md](THREAT_MODEL.md).
- [ ] Commit mesajları yukarıdaki stile uyuyor.

## Changelog

Her değişiklik `CHANGELOG.md` en üstündeki `## Unreleased` altına bir satır ekler (başlık yoksa en yeni sürümün üstüne oluştur). Kullanıcı için yaz: ne değişti ve ne yapması gerekir, örneğin `- Sync: a ball glued to the feet on the floor goes back to the server.` Satır alanla başlar (`Security:`, `Sync:`, `Docs:`...). Satırlar İngilizce yazılır.

**Kendi başına sürüm yükseltme veya etiket atma.** Sürümleri bakımcı yükseltir ve Unreleased satırlarını yeni bir sürüm bölümünde birleştirir. `package.json`, `CMakeLists.txt` ve benzeri dosyalardaki sürüm numaralarına dokunma.

## Rehber ve nasıl güncellenir

Bu deponun okuma rehberi `guide/` altındadır: bir giriş sayfası ([guide/README.tr.md](guide/README.tr.md)), `guide/en/<modül>/` altında modül başına bir klasör ve `guide/tr/<modül>/` altında Türkçe ikizi, ayrıca her modülün kaynağının yanında `ARCHITECTURE.md` / `ARCHITECTURE.tr.md`. Bir modülü değiştirirsen rehber sayfasını ve mimari dosyasını aynı pull request içinde güncelle, elinden geliyorsa iki dilde (yalnızca birini yazarsan pull request'te belirt). Sade stili koru: nedir, kim kullanır, nereye bakılır, nerede ısırır. Her göreli bağlantının hâlâ bir dosyayı gösterdiğini kontrol et: repo kökünden `python3 .github/scripts/check-links.py` bunu yapar, Docs workflow'u da her pull request'te çalıştırır. Diğer repolara (SDK'lar, Tsunagi, Kura, Docs) GitHub adresiyle link ver, onlara giden göreli yol CI'da kırılır.

## Güvenlik

Tehdit modeli [THREAT_MODEL.md](THREAT_MODEL.md) içindedir. Güvenlik sorununu herkese açık issue'da değil, Ansekai deposundaki `SECURITY.md` içindeki e-postaya özel olarak bildir.
