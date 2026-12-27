# `backend/src/plugins` mimarisi

İngilizce sürüm: [ARCHITECTURE.md](ARCHITECTURE.md). Modül dizini: [guide/tr/backend-plugins/README.md](../../../guide/tr/backend-plugins/README.md). Fonksiyon fonksiyon ayrıntılı bölümler: [bölüm 1](../../../guide/tr/backend-plugins/part-1.md), [bölüm 2](../../../guide/tr/backend-plugins/part-2.md), [bölüm 3](../../../guide/tr/backend-plugins/part-3.md), [bölüm 4](../../../guide/tr/backend-plugins/part-4.md).

Önce kelimeler. **Ansekai** oyun backend'idir. **Plugin**, oyun sahibinin yüklediği bir Luau script'idir (Luau, sandbox içinde çalışan bir Lua türüdür). Plugin **handler** kaydeder: `rpc` (istemci adıyla çağırır), `hook` (`player.signed_in` gibi bir olayda çalışır), `job` (her N saniyede çalışır). **Loop**, adımlar arasında canlı kalan script'tir (`start`, `tick`, `stop`). **Room** (oda) bir loop'un yürüttüğü canlı maçtır; oda kodu ayrıca `join`, `leave`, `message`, `cheat` olaylarını duyar. **Kumi** Luau'ya çevrilen görsel script katmanıdır. **Main** merkezi sunucudur, **node** oda barındıran ek sunucudur, oyunun **home**'u veritabanını tutan sunucudur; **remote room** home olmayan bir node'da çalışan odadır. **Tsunagi** io_uring ağ motorudur, **Kura** nesne deposudur. **Machine** (makine) bellek limiti olan tek bir Luau VM'idir. Buradaki **world** bir fizik dünyasıdır; **sync** fizik senkron özelliğidir (istemci nesne oynatır, sunucu kontrol eder).

## 1. Parçalar ve birbirleriyle konuşmaları

```
                  +-------------------------------+
 Panel (yönetim)->|                               |
 Oyun istemcisi ->| routes.cpp                    |--compile/inspect/run-->+---------+
 players/routes   | (HTTP, execute, hook, job,    |                        | vm.cpp  |
  fire()       -->|  havuz), code_cache.cpp       |<------RunResult--------| Luau    |
 main.cpp tick -->|                               |                        | sandbox |
  run_due_jobs    +-------------------------------+                        +----+----+
                                                                                |
 loops/loops.cpp, rooms/rooms.cpp, rooms/routes.cpp --LoopMachine-------------->|
 rooms/network.cpp -------------------------- compile + run ------------------>|
                                                                                |
         vm.cpp her makineye şunları açar:                                      v
           ansekai.data / realtime / storage / cache / rooms  -> diğer modüller
           ansekai.mail                  -> game_mail/order.cpp (çalışmanın transaction'ı içinde sıraya giren bir mail)
           ansekai.physics / physics2d   -> physics.cpp / physics2d.cpp (Jolt / Box2D)
                                             \__ physics_memory.cpp (sayan ayırıcı)
           ansekai.room.state            -> replica.cpp   (yalnızca odanın Replica'sı varsa)
           ansekai.history               -> history.cpp   (yalnızca odanın History'si varsa)
           ansekai.room.world / .sync    -> physics.cpp   (oda sahnesi ve senkron nesneler)
```

- `vm.hpp`, `routes.cpp`, diğer modüller ve `vm.cpp` arasındaki sözleşmedir. `RoomLink`, bir odanın uyguladığı soyut sınıftır; Luau bununla odayla konuşur (send, broadcast, kick, state, world, history). `LoopMachine` canlı tutulan makinedir.
- `code_cache.cpp` yayımlanmış bytecode'u plugin, loop ve odalar için tek önbellekte tutar (`plugins::compiled`); kod orada yoksa `compile` çağırır.
- Bilgi yönü: `vm.cpp` physics, replica ve history modüllerini bilir (onların `open` fonksiyonlarını çağırır). Onlar `vm.cpp`'yi bilmez; makineye yalnızca bir `Host` (physics) ya da `RoomLink` (replica, history, oda world'ü) üzerinden ulaşırlar.
- Çağıranlar (grep ile kontrol edildi): `main.cpp` `add_routes` ve `run_due_jobs` çağırır; `players/routes.cpp` `fire`, `call_access`, `lane_of`, `client_call` çağırır; `loops/loops.cpp`, `rooms/rooms.cpp`, `rooms/routes.cpp` `LoopMachine` kurar; `rooms/network.cpp` `compile` ve `run` çağırır.

## 2. Ana veri akışları

### 2.1 Plugin yayınlama (panel)

```
panel_save    -> plugins.source / graph (taslak, hiçbir şey çalışmaz)
panel_publish -> read_panel_call -> put_live:
                   compile -> (hata?) 400 code_error
                   inspect -> handler listesi (hata?) 400 code_error
                   yeni plugin_versions satırı -> plugin_handlers yeniden kurulur
                   (job sıraları isme göre korunur) -> plugins.live_version = n
panel_rollback-> eski sürümün kaynağıyla put_live (ayrıntı bölüm 3'te)
```

### 2.2 İstemci bir rpc çağırır

```
POST /api/plugins/call
  http_call: JSON nesnesi mi? -> request_access(..., "plugins") -> call_access (kendi ayarı?)
           -> lane_of (X-Ansekai-Lane başlığı) -> check_gate (hız, limit, peer kuralları)
           -> client_call:
                plugin_handlers'ta rpc handler'ı bul -> oturum kontrolü (public değilse)
                -> bytecode_of (plugin id + sürüm anahtarıyla plugins::compiled, yoksa plugin_versions'dan derle)
                -> execute:
                     usage::cpu::Scope -> Transaction (run_limits) -> HeldChanges -> plugins::run(...)
                     Done ve dry değil mi? -> commit, tutulan realtime değişikliklerini bırak
                     değilse geri al (transaction commit'siz biter)
                     log + kullanım sayacı (dry run'larda yok)
                -> answer_of -> 200 / 422 / 500
```

### 2.3 Hook ve job'lar

```
players/routes.cpp: fire(game, "player.signed_in", player) -> run_later -> havuz.submit(şerit = tür + oyun, grup = oyun)
main.cpp tick "jobs": run_due_jobs -> next_run'ı ÖNCE ilerletir -> run_later
havuz thread'i: access bul (find_access_by_id) -> bytecode_of -> execute (dry değil)
şerit kuyruğu dolu -> çalıştırma kaybolur, geliştiriciye dakikada en fazla bir log satırı
kullanım limiti aşıldı (usage::over_limit) -> çalıştırma sessizce atlanır
```

### 2.4 `vm.cpp` içinde tek seferlik çalıştırma

```
run(request): Context + open_machine -> load_code (TEPEYİ çalıştırır, handler'ları kaydeder)
  -> references içinde "kind:name" bul -> lua_pcall(handler, ctx, params)
  -> sonuç sırası: Failed > TimedOut > veritabanı hatası > OOM > Crashed > Done
  -> sonuç JSON olarak okunur (en çok 64 KiB) -> ~Machine state'i kapatır
```

### 2.5 Bir oda adımı

```
rooms.cpp (tick) -> History::begin(now)         yeni kare = son karenin kopyası
                 -> Replica::flush()            yazılanları N numaralı değişikliğe kapat
                 -> LoopMachine::step(Tick)     "tick" / "join" / "message" ... çağırır
                       Luau: ansekai.room.state.set(...) -> Replica::set
                             ansekai.history.record(...) -> History::record
                             ansekai.physics.world(...):step() -> Jolt (Paying -> sayan ayırıcı)
                 -> oyuncu başına: Replica::ack (güvenilmez oyuncular), Replica::delta -> paket ya da ""
atış mesajı: ansekai.history.raycast(time, ...) -> zamanı kısıtla -> History::at (iki kareyi karıştır) -> vuruş
```

### 2.6 Remote odada veri çağrısı

```
handler ansekai.data.get çağırır -> sıra sarmalayıcısı (kTurnWrapper, Luau): başka handler
  Player Data sırasını tutarken yield eder -> api_call<home_call> -> home'un cevabı için future
  -> handler WaitingHandler listesine girer; sonraki adım onu cevapla (ya da lua_resumeerror ile) sürdürür
```

## 3. Durum ve nerede durduğu

| Durum | Nerede | Ömrü |
|---|---|---|
| Plugin satırları: `plugins`, `plugin_versions`, `plugin_handlers`, `live_version`, job `next_run` | Veritabanı (`db::Database` ile) | kalıcı |
| Plugin logları ve kullanım | Veritabanı logları ve `usage` sayacı | o modüllere bağlı |
| Derlenmiş kod (`plugins::compiled`) | Süreç belleği: plugin, loop ve odalar için tek `CodeCache`, 128 MB; en uzun süre kullanılmayan önce gider | süreç |
| "Kuyruk doluydu" söylenme zamanları (`run_later`) | Süreç belleği, static mutex ve oyuna göre map | süreç |
| Arka plan thread havuzu (`background()`) | Süreç, fonksiyon içi static `core::ThreadPool` (8 thread, kuyruk 8192, şerit başına 256, oyun başına 2 thread) | süreç |
| Tek seferlik makine (Luau state, `Context`) | Heap, `Machine` bekçisine ait | bir `run` |
| `LoopMachine` durumu (Luau state, `waiting`, `turn_waiting`) | Heap, odaya ya da loop'a ait | odanın ya da loop'un ömrü |
| Fizik world ve body'leri (Jolt, Box2D) | Heap, ayırıcı tarafından `Host.bytes`'a sayılır; tutamaçlar Luau userdata | makinenin ömrü (ya da world bırakılana kadar) |
| Oyun başına 2D world sayısı | `physics2d.cpp` içinde `worlds_of_game`, `worlds_mutex` altında | süreç |
| Oda durumu (`Replica`) | Odanın belleği: anahtar -> bayt, değişiklik numaraları, silinenler (512 hatırlanır) | oda |
| Oda geçmişi (`History`) | Odanın belleği: `rate * 1s + 1` karelik halka | oda |
| Dosyalar | Yok. Modül kendisi dosya yazmaz (storage çağrıları storage modülüne gider) | yok |

## 4. Thread'ler ve kilitler

- HTTP handler'ları (`http_call`, panel route'ları, `client_call`) sunucunun istek thread'lerinde çalışır. `execute` thread'in kendi veritabanı bağlantısını alır (`db::thread_connection`); yani her çalıştırmanın kendi transaction'ı vardır. Çok uzun süren ya da bir satırı çok bekleyen ifadeyi `run_limits` bitirir; loop'lar ve odalar `step_limits`, uzak odaların yazmaları `write_limits` kullanır.
- Hook ve job'lar `background()` havuzunun thread'lerinde çalışır. Şerit bir oyunun hook'ları ya da job'larıdır, her biri 256 bekleyen; bir oyun aynı anda 2 thread alır.
- Odalar ve loop'lar `LoopMachine::step`'i kendi sürücülerinden çağırır. `LoopMachine` aynı anda tek thread'e aittir; `step`'i iki thread'den birden çağırma. Bir odayı hangi thread'in sürdüğü `rooms/rooms.cpp`'de belirlenir (belirsiz: bu modülün dosyalarında okunmadı).
- Bu modüldeki kilitler: `CodeCache`'in mutex'i (yalnızca arama ve ekleme sırasında tutulur, derleme ve veritabanı sorgusu sırasında tutulmaz; yani iki thread aynı sürümü birer kez derleyebilir); `run_later`'ın söylenme-zamanı mutex'i; `physics2d.cpp`'deki `worlds_mutex` (Box2D world'lerinin oluşturulması, yok edilmesi ve oyun başına sayı).
- `physics_memory.cpp`'deki `thread_local Host *current`: `Paying` bunu ayarlar, böylece ayırıcı kimin hesabına yazacağını bilir. Sayım, her bloğun önündeki bir başlığa yazılan `std::atomic<int64_t>` sahip sayacıdır; bu yüzden bir blok sonra, başka bir çağrıdan ya da yıkıcıdan serbest bırakılsa da doğru sahipten düşülür.
- Fizik, onu isteyen kodun adımı içinde tek thread'lidir (`CMakeLists.txt`'deki yoruma bak).
- Modülün kendi kilitleri altında callback çağrılmaz.

## 5. Nasıl bozulur, nasıl toparlanır

- Kötü kaynak: `compile` bir hata metni döndürür (asla throw etmez). Panel 400 `code_error` alır; hiçbir şey yayınlanmaz.
- Bir çalıştırma bir `Outcome` ile biter. Yalnızca `Done` commit eder. `Failed`, `TimedOut`, `OutOfMemory`, `Crashed` ve dry run'lar geri alınır. Tutulan realtime değişiklikleri de onlarla atılır.
- Commit hatası: `DatabaseError`, "the database refused the changes" metniyle `Crashed` olur.
- İstemci cevapları: `Done` 200, `Failed` plugin'in kodu ile 422, `TimedOut` 500 `plugin_timeout`, `OutOfMemory` 500 `plugin_out_of_memory`, diğerleri ayrıntısız 500 `plugin_error`. Ayrıntı yalnızca sahibine, loglarda gider.
- Havuz thread'lerindeki istisnalar yakalanıp stderr'e yazılır; thread yaşamaya devam eder.
- Başarısız bir job, bir sonraki sırasına kadar yeniden denenmez (`next_run` çalıştırmadan önce ilerletilir).
- Kuyruk dolu ya da kullanım limiti aşılmış: hook ya da job atılır; hiçbir şey yeniden denemez.
- Makinede `bad_alloc` `OutOfMemory` verir. Luau bellek hatası da `OutOfMemory` verir. Süre aşımını `interrupt` kancası yakalar (çöp toplama sırasında değil; sonraki kontrol yakalar). Luau kütüphanesinin kendi uzun döngüleri olan fonksiyonları da onu çağırır (`cmake/luau-time.cmake`), JSON'a ya da bir odanın durumuna okunan her tablo da. Jolt'un bir adımı kodun süresiyle biter (`StepTime`), Box2D'ninkinin bir çift sınırı vardır ve ona ulaşınca daha fazlasını aramaz (`cmake/box2d-pairs.cmake`).
- Dolu bir makine diğerleri gibi kapanır: `Machine` state'i ilk andan itibaren tutar, `error_text` de kodun fırlattığını makineden bellek istemeden okur. Bir hata asla boş değildir, hatalar ve log satırları her zaman UTF-8'dir.
- Kod çalışırken sunucu ölür: kimin kodu olduğunu `core::crashes` yazmıştır. Sunucunun bir gün içinde iki kez birlikte öldüğü oyunun kodu o sunucuda dinlenir, `inspect` ve `run` da onu reddeder: ilk seferde bir gün, sonraki her ölümde iki katı, en çok dört gün. Oyunları üç ölüm getiren bir hesap bütün oyunlarıyla dinlenir. Yeni bir derleme baştan başlar.
- Loop ve oda: bir adımdaki hata `TickResult` içinde döner, ne yapılacağına sahibi karar verir. Yükleme hatası `LoopMachine::error()` ile alınır; çağıranlar bunu kontrol etmelidir.
- Remote oda: home'u bekleyen handler `WaitingHandler` olarak tutulur. En çok 1024 tane bekler. Kendiliğinden yield eden handler "a handler can't yield..." hatası alır.
- Replica: güvenilmez bir oyuncunun ack'leri kesilirse silinenler listesi kırpılır (512) ve oyuncu tam durum alır. History: kaydedilmeyen bir body olduğu yerde kalır.

## 6. Güvenlik sınırları

Neye güvenir:
- Bytecode'a yalnızca `compile`'dan geldiyse. Luau bytecode'u doğrulamaz, bu yüzden yabancı baytlar asla yüklenmemelidir.
- Çağıranın `GameAccess`'ine (`players::request_access` ve `check_gate` kontrol etti).
- `RoomLink` uygulamalarına (rooms modülü).

Neyi kontrol eder:
- Panel route'ları: giriş yapmış kullanıcı, geçerli UUID, oyunun sahibi mi (`panel_game`), plugin o oyuna ait mi.
- Kaynak boyutu (`kMaxSourceSize` 64 KiB), isim uzunluğu, oyun başına plugin sayısı (50).
- İstemci route'u: JSON nesne gövdesi, public olmayan rpc için oturum, `call_access`'ten sonra gate (hız, limit, peer kuralları). Gate'i `call_access`'in önüne alma.
- Sandbox içinde: `luaL_sandbox`, `debug` kaldırılmış, `ansekai` alt tabloları elle salt okunur yapılmış, kodun tepesinin veritabanı erişimi yok, süre/bellek/API çağrısı/log/mesaj limitleri, tablo derinliği 32, sonuç 64 KiB, JSON değerleri bütçeyle okunur.
- Oyuncu kimlikleri `db::id`'den geçer ve veritabanında kontrol edilir (`player_argument`); anahtarlar, isimler ve fail kodları doğrulanır.
- `ansekai.mail.send` bir oyuncu alır, asla bir adres değil, ve kod bir adresi hiç duymaz. Hata veren ya da deneme olan bir çalışma hiçbir şey göndermez. Bütün kuralları [game_mail](../game_mail/ARCHITECTURE.tr.md) içindedir.
- Fizik: seçenek değerleri sonlu ve aralıkta olmalı, metatable çağrı ortasında kod çalıştıramasın diye ham okumalar (`lua_rawgetfield`), tutamaçlar kullanılmadan önce canlı mı diye bakılır, bellek makinenin hesabına yazılır. Her dünyanın ağacı düğümleri bitmeden yeniden kurulur (`Tree`).
- Bir odanın durumu: bir değer 16 KB'tır, anahtarlar okunurken sayılır, silinen anahtarlardan hatırlananların kendi sınırı vardır ve odanın belleğinde sayılır. History'nin bir adı ya da id'si 128 karakterdir.
- Panel cevapları tam hata metni taşıyabilir (okuyan sahibi); istemci cevapları asla taşımaz.

## 7. Performans limitleri

| Limit | Değer |
|---|---|
| Bir çalıştırmanın / loop makinesinin belleği | 8 MiB / 16 MiB (Luau ve fizik birlikte) |
| Bir çalıştırmanın kod süresi | 100 ms (sunucu çağrısı bekleme süresi geri eklenir), duvar saati 5 s |
| Loop adımı duvar saati | 1 s, `leave` ya da `stop` için 5 s |
| Bir çalıştırmanın / adımın veritabanı ifadesi | 3 s / 1 s, başka bir çalıştırmanın tuttuğu satır için 1 s; `leave` ya da `stop` içinde 4 s, uzak bir odanın yazmaları için 4,5 s |
| Sunucu API çağrıları | çalıştırma başına 100, loop adımı başına 50 |
| Loglar | 20 satır, her biri 500 bayt |
| Sonuç / tablo derinliği | 64 KiB / 32 |
| Job aralığı, plugin başına job | 60 sn ile 30 gün, 64 |
| Plugin başına rpc | 256, yayımlanırken sayılır |
| Adım başına oda gönderimi | 1000 mesaj, 4 MiB |
| Havuz | 8 thread, kuyruk 8192, oyun başına 256 hook ve 256 job, oyun başına 2 thread |
| Fizik | makine başına 4 world, world başına 4096 body, adım 0.25 sn'de kesilir, adım başına 1024 temas, süreçte oyun başına 256 2D world |
| Replica | anahtar 200 B UTF-8, değer 16 KiB, 10000 anahtar, toplam 2 MiB, 512 silinen hatırlanır |
| History | 128 body, 8 parça, 32 parça adı, 1 sn tutulur |
| Derlenmiş kod | plugin, loop ve odalar için birlikte 128 MB |
| Yavaşlatma | `kSlowdown` 1'dir, sanitizer'la 10'dur; her süre limitini çarpar |

Bilmeye değer maliyetler: her `Paying` nesnesi bir thread-local ayarlar; `player_argument` çağrı başına bir veritabanı sorgusu yapar; geçmiş halkası tüm kareleri başta ayırır (`rate * kKeptSeconds + 1`); `History::memory` kapasiteyi sayar, yani yalnızca büyür.

## 8. Nasıl test edilir

- `backend/tests/rooms_test.cpp`: `values_round_trip`, `reliable_players_get_only_changes`, `unreliable_players_resend_until_acked`, `removals_have_a_size`, `a_removal_reaches_a_player_before_its_ack` (Replica ve ikili biçimi), `history_looks_back` (History halkası, geri sarma, yok sayma listesi, `forget`).
- `backend/tests/fuzz/luau_fuzz.cpp` (`machine.hpp`, `luau.dict`, `seeds` ile): sandbox üzerinden düşmanca Luau. `backend/tests/fuzz/physics_fuzz.cpp`: rastgele fizik çağrıları (3D ve 2D world'ler).
- Uçtan uca, `backend/tests/e2e/server_code.py`: `test_plugins`, `test_loops`, `test_physics`, `test_hostile_arguments`, `test_plugin_settings`, `test_deploy_keys`, `test_cli`.
- Uçtan uca, `backend/tests/e2e/rooms.py`: `test_rooms`, `test_room_fairness`, `test_fps_example`, `test_cubes_example`, `test_webtransport`. `backend/tests/e2e/sync.py`: `test_sync`, `test_world_objects`, `test_interest`, `test_sync_calls`, `test_web_sync`.
- Plugin'lere dokunan diğer e2e dosyaları: `security.py`, `soak.py`, `load.py`, `native.py`, `network.py`, `storage.py`, `kumi.py`, `oauth.py`.
- `backend/tests/e2e/game_mail.py`: plugin'lerden ve başka bir sunucudaki odadan `ansekai.mail.send`, ve `player.verified` hook'u.
- `backend/tests/code_test.cpp`: kütüphane süreye uyar ve aynısını bulur, gelip giden gövdeler, zamanında biten bir adım, dolu bir makine. `backend/tests/crashes_test.cpp`: sunucunun birlikte öldüğü kod.
- `routes.cpp`'ye yalnızca e2e testleri üzerinden ulaşılır.

## 9. Nasıl eklenir ya da değiştirilir

1. **Yeni sunucu API fonksiyonu** (örneğin `ansekai.data.exists`): `vm.cpp`'de diğer `data_*` fonksiyonlarının yanına `int data_exists(lua_State *state, Context &context)` yaz, kullanıcı hataları için `ApiError` fırlat, `open_machine` içinde `lua_setreadonly`'den önce `add_api(state, context, "data", "exists", api_call<data_exists>)` ile kaydet. Player Data fonksiyonuysa `wrap_data_calls`'a ekle; home, `call_home` içinde modül ve ismi anlamalıdır.
2. **Yeni API grubu**: `lua_createtable` ile tabloyu yap, `add_api` ile fonksiyonları ekle, `lua_setreadonly(state, -1, 1)`, sonra `open_machine` içinde `lua_setglobal(state, "ansekai")`'dan önce `lua_setfield(state, -2, "name")`.
3. **Yeni hook adı**: `vm.cpp`'deki `kHooks`'a ekle ve olayın olduğu yerden `plugins::fire(game_id, "<hook>", player_id)` çağır (`players/routes.cpp`'ye bak). Bugünkü hook'lar `player.registered`, `player.signed_in` ve `player.verified`'dır.
4. **Yeni oda olayı**: `add_hook`'un oda dalını ve `LoopMachine::step` içindeki iki `tick.phase` kontrolünü genişlet; rooms modülü o evreyle bir `Tick` üretmelidir.
5. **Yeni panel route'u**: `routes.cpp`'nin anonim namespace'inde bir fonksiyon yaz, tek plugin'li route'larda `read_panel_call` ile başla, `add_routes` içinde kaydet.
6. **Yeni plugin kolonu**: `ANSEKAI_PLUGIN_COLUMNS`'un sonuna ekle, `plugin_json` içinde oku; yeni kolon yeni bir migration ister (eskisini asla düzenleme).
7. **Yeni outcome**: `vm.hpp`'deki `Outcome`'u genişlet; `answer_of`, `write_logs`, `execute` içindeki "bad run" testi ve `panel_test` içindeki outcome metnini güncelle.
8. **Limit değiştirme**: `vm.cpp`, `routes.cpp`, `physics.hpp`, `replica.hpp` ya da `history.hpp` başındaki sabitleri düzenle. Hata metinlerine ve onu anlatan Docs'a bak; plugin testlerini yeniden çalıştır. Panel editörü kaynak limitinin kendi kopyasını tutuyor olabilir (belirsiz: burada kontrol edilmedi).
9. **Yeni body metodu (3D ya da 2D)**: anonim namespace'te `live_body` ve `finite` kullanan bir `static int body_...` fonksiyonu yaz, sonra `physics::open` ya da `open_2d` içindeki Body listesine ekle. Çağrı bellek ayırabiliyorsa `Paying` ekle.
10. **Yeni oda durum fonksiyonu**: `Replica`'ya bir metot ekle, `replica.cpp`'de `state_<name>` yaz, `replica::open` içindeki `functions[]`'a ekle.
11. **Yeni geçmiş şekli ya da Lua fonksiyonu**: [bölüm 1](../../../guide/tr/backend-plugins/part-1.md#nasıl-değiştirilir)'deki "Nasıl değiştirilir"e bak.
12. **Oda bağlantısına yeni yetenek**: `vm.hpp`'deki `RoomLink`'e zararsız varsayılanı olan bir virtual ekle, `rooms/rooms.cpp`'de override et, `open_machine`'in `ansekai.room` kısmında Lua'ya aç; `rooms/routes.cpp`'deki `Draft` varsayılan üzerinden çalışmaya devam etsin.
13. **Yeni paket türü**: baytı `replica.hpp`'ye ekle (istemci `0x8x`, sunucu `0x9x`), `rooms.cpp` ve `webtransport/server.cpp`'de işle.

Kod değiştirirken akılda tutulacak tuzaklar: bytecode yalnızca `compile`'dan; bellek ayırabilen her motor çağrısından önce `Paying`; motor blokları yalnızca `physics::release` ile serbest bırakılır; `execute` içinde `HeldChanges` `Transaction`'dan önce gelsin; `add_job` hata metni aralık limitlerini ters söylüyor (gerçek kural en az 60 sn, en çok 30 gün).
