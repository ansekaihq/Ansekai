# ARCHITECTURE: games

Sembol sembol ayrıntı: [part-1](../../../guide/tr/backend-games/part-1.md). Dizin: [README](../../../guide/tr/backend-games/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Terimler: Ansekai = oyun backend'i. Tsunagi = io_uring ağ motoru. Kura = nesne deposu. **main** = hesap veritabanını tutan merkez sunucu. **node** = filodaki herhangi bir sunucu. **home** = oyunu ömür boyu çalıştıran node. **module** = oyunun bir özellik alanı (auth, data, realtime, plugins, storage, cache, content). **locked** = oyun planın limitini aşıyor.

## 1. Parçalar ve nasıl konuşurlar

```
 routes.cpp  (HTTP işleyicileri, doğrulama, mail, JSON)
    |-- modules.cpp (izinli değerler, sahiplik, ayar yazıcıları, find_game)
    |-- games.cpp   (list/create/change_plan/apply_game_limit/purge)
    +-- limit.cpp   (enforce_game_limit = apply_game_limit + yerel istemcileri kes)
```

- `routes.cpp` girdiyi doğrular ve ayarlayıcıları çağırır. Dışarıyı da çağırır: `homes::place/hold/open_remote/stop_remote/push_user`, `billing::subscribed/refresh_limits`, `loops::apply_plan/stop_game`, `players::stop_clients`, `players::set_email`, `cache::drop_game`, `game_mail::forget_logins`, `game_mail::post::release_name`, `limits::parse_policy`, `mail`.
- `modules.cpp` token ve misafir ayarlarını `players::` fonksiyonlarına iletir.
- `games.cpp`, `auth::plan_or_free`, `auth::plan_store::hold` ve `usage::account_totals` kullanır.
- `limit.cpp`, `loops::stop_game` ve `players::follow_hold` kullanır.

## 2. Ana veri akışları

Oyun oluşturma:

```
POST /api/games -> create()
  clean_name, homes::place
  Transaction (dış)
     create_game (iç = SAVEPOINT): kullanıcı satırını kilitle, say (ya da bir jam'in boş yeri), INSERT
     homes::hold: seçilen sunucu hâlâ yeni oyun kabul ediyor mu? Etmiyorsa yeniden homes::place
     UPDATE games SET home, region, state
  commit  (satır kilidi açılır)
  home uzakta mı? homes::open_remote -> olduysa: state ready (201)
                                     -> olmadıysa: pending kalır (202), main tekrar dener
  mail: oyun oluşturuldu
```

Plan değişikliği:

```
POST /api/plan -> set_plan()
  sellable_plan, planlar açık, abonelik yok, daha pahalı değil
  change_plan: planı tut, kullanıcıyı kilitle, oyun <= limit, kullanım <= depolama, UPDATE plan + account_revision+1
  loops::apply_plan, billing::refresh_limits, homes::push_user, mail
```

Oyun limiti:

```
apply_game_limit: kullanıcıyı kilitle, oyunları sırala (preferred_at DESC NULLS LAST, created_at, id),
   ilk N açık, kalanı locked_at=now(); değiştiyse: account_revision+1
   süren bir game jam'in yerindeki oyun sayılmaz ve açık kalır (ANSEKAI_GAME_OF_A_JAM)
enforce_game_limit: değiştiyse -> kilitliler için loops::stop_game, players::follow_hold
```

Silme: yumuşak silme (`deleted_at`), yerel ya da uzak durdurma, mail hesaplarının parolalarını boşaltma (`game_mail::forget_logins`), bizdeki adresini bırakma (`game_mail::post::release_name`, her zaman main'de), `enforce_game_limit`; 60 gün sonra `purge_game` (`network/homes.cpp` çağırır).

## 3. Durum ve nerede yaşar

- Bu modülde bellekte durum yoktur. Her şey PostgreSQL'dedir: `games` (`deleted_at`, `locked_at`, `preferred_at`, `purged_at`, `home`, `region`, `state`, `sdks`), `game_modules`, `game_auth_methods`, `users` (`plan`, `account_revision`) ve `purge_game`'in sildiği, başka modüllere ait tablolar (`kTables` içinde 38 tane).
- Burada dosya yazılmaz. Dosya satırları silinir; baytlar Storage çöpüne gider, süpürme (sweep) Kura'dan kaldırır.
- `account_revision`, diğer node'ların değişikliği fark etme yoludur (`homes::push_user` ve revision kontrolü; tam taşıma yolu (unclear: bu modülün dışında)).

## 4. Thread'ler ve kilitler

- Bütün rotalar `RouteMode::Blocking`: ağ döngüsünün dışında çalışır ve `db::thread_connection()` kullanır, yani worker thread başına bir veritabanı bağlantısı.
- Tek kilit, `locked_game_count` içindeki kullanıcı satırı `FOR UPDATE` kilididir; dış transaction bitene kadar tutulur. Hesap başına create, plan değişikliği ve limit uygulamayı sıraya koyar.
- `Transaction` iç içe girer: en dıştaki `BEGIN`, içtekiler `SAVEPOINT` gönderir.
- `enforce_game_limit`, transaction commit edildikten sonra çalışır; loop'lar ve istemciler kilit altında durdurulmaz.

## 5. Nasıl bozulur, nasıl toparlanır

- Commit edilmeyen transaction: `Transaction` yıkıcısı geri alır.
- Create sırasında uzak home cevap vermezse: oyun `pending` kalır; main bir süre tekrar dener, home hiç gelmezse oyunu bırakır.
- Son yer için iki istek: ikincisi kilitte bekler, sonra `LimitReached` alır.
- Aynı isim iki kez: unique violation `NameTaken` (409) olur.
- Purge 1000 satırlık adımlarla gider, her adım kendi transaction'ıdır. Yarıda kalan sonraki turda oradan devam eder; `purged_at`, hiçbir şey kalmayınca yazılır.
- Modülde bozuk saklı JSON: `module_json` hata fırlatan parse kullanır (unclear: router bunu yakalıyor mu).

## 6. Güvenlik sınırları

- Güvenilen: `auth::request_user` ile gelen oturum açmış kullanıcı.
- Kontrol edilen: sahiplik (`owns_game` ya da `WHERE owner_id`), uuid biçimi (`is_uuid`), isimler (`clean_name`), izinli listeler (mode, encryption, key exchange, SDK, delivery), limit politikası (`limits::parse_policy`), Google client id biçimi, parola uzunluğu, sayı aralıkları.
- Başkasının oyunu ile olmayan oyun aynı 404'ü verir.
- `refuse_stopped`: kilitli bir oyuna (423) ya da askıdaki bir hesabın oyununa (`until` ile 403), iletme kancasından geçmeyen yollarda da (dünya yüklemeleri, panelin dosyaları) yeni bir şey girmez.
- Kaçışsız: `array_of` ve `set_google_clients` `{a,b}` yazısını elle kurar; rotadaki kontroller korunmalı.
- `purge_game` içindeki `std::format` yalnızca sabit tablo adlarını kullanır.
- Paddle aboneliği ve daha pahalı planlar `/api/plan` ile değiştirilemez.

## 7. Performans sınırları

- `find_game` yaklaşık 9 sorgu çalıştırır; sık çalışan yolda kullanma.
- Sayfa boyu 25, sayfa en çok 1.000.000, arama en çok 254 karakter.
- İsim en çok 60, token günü en çok 3650, Google client en çok 10.
- `purge_game` 38 tabloda adım adım çalışır, bir turda on saniye; çok büyük bir oyun birçok tur sürer ve bu sırada kimseyi bekletmez.
- `change_plan` içindeki `account_totals` satır kilidi altında çalışır.

## 8. Testler

- `backend/tests/e2e/games.py`: `test_games`, `test_game_limit_race`, `test_modules`, `test_players`, `test_sdk_access`.
- Rotalara dokunan diğer e2e dosyaları: `accounts.py`, `billing.py`, `players.py`, `content.py`, `realtime.py`, `usage.py`, `faults.py`, `fuzz.py`.
- `backend/tests/http_test.cpp`, `limits_test.cpp`, `billing_test.cpp` (yakın kodu sınayan birim testleri; (unclear: hangisi `games`'i doğrudan kapsıyor)).

## 9. Nasıl eklenir / değiştirilir

1. **Yeni modül**: `kModules`'e ekle, `GameDetail`'e bir `ModuleConfig` ekle, `find_game`'de doldur, `routes.cpp` içindeki `detail`'e ekle, `allowed_mode`'u kontrol et.
2. **Yeni SDK**: `kSdks` (motor eklentisiyse `kEngineSdks` de).
3. **Yeni encryption/key exchange**: liste yalnızca kaydetmeyi sınırlar; önce taşıma katmanında gerçek destek olmalı.
4. **Yeni oyun tablosu**: `purge_game` içindeki `kTables`'e ekle, çocuklar önce.
5. **Yeni rota**: `routes.cpp`'de işleyici (JSON kontrolü, `request_user`, doğrulama), `modules.cpp`'de `owns_game` ile başlayan ayarlayıcı, `add_routes`'a kayıt. Panel hata kodu yazılarını eşleştirir, onları yeniden adlandırma.
6. **Kolon değişikliği**: yeni migration ekle; yazılmış olanı asla değiştirme.
7. **Hangi oyunların kilitleneceğini değiştirmek**: `apply_game_limit` içindeki `ORDER BY`.
