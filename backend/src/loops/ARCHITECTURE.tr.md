# ARCHITECTURE: loops

**Loop**, sunucunun saniyede sabit sayıda kez (**tick rate**) çalıştırdığı bir Luau betiğidir (Luau = projenin küçük betik dili; Kumi = onun görsel graf hali). Bu modül onları çalıştırır. Terimler: **main** = ana sunucu, **plugin** = sandbox içinde çalışan Luau kodu (loop'lar onun VM'ini kullanır, `plugins::LoopMachine`), **plan** = sahibin aboneliği, **Tsunagi** = HTTP sunucusunun altındaki io_uring ağ motoru.

Fonksiyon bazında ayrıntı: [part-1](../../../guide/tr/backend-loops/part-1.md). İndeks: [README](../../../guide/tr/backend-loops/README.md).

## Parçalar ve nasıl konuşurlar

```
 admin panel --HTTP--> panel_* handler'ları (anonim namespace, RouteMode::Blocking)
                          |  DB satırları: loops, loop_versions
                          v
                 launch() -> compile_version() [plugins::compiled] -> Instance
                          |
                          v
   +----------------------- Host (static tekil) ----------------------------+
   | mutex_       : queue_ (zaman -> Instance), running_ (id -> Instance)    |
   | budget_mutex_: budgets_ (oyun -> Budget)                                |
   | log_mutex_   : logs_ (bekleyen log satırları)                           |
   | held_        : core::Allowance (oyun -> thread'lerdeki zaman)           |
   | timer_ (1 jthread, schedule)  --submit-->  pool_ (4 thread, work/step)  |
   +--------------------------------------------------------------------------+
   diğer modüller çağırır: stop_game / stop_games_of / apply_plan / live /
                           meter_memory / flush_logs / resume / add_routes
```

Genel API (`loops.hpp`): `add_routes`, `resume`, `apply_plan`, `stop_game`, `stop_games_of`, `Live`, `live`, `meter_memory`, `flush_logs`. Geri kalan her şey `loops.cpp` içinde özeldir.

## Ana veri akışları

Publish ve start:

```
 save    -> UPDATE loops.source/graph            (canlı değil, derlenmez)
 publish -> derle + check_code -> TX: INSERT loop_versions, 30'a kırp, UPDATE live_version
            -> şu an çalışıyorsa: yeniden launch() (yeni kod eskisinin yerine geçer, durum kaybolur)
 start   -> kontroller (overage, yayında mı, hız, en çok çalışan) -> running=true -> launch()
```

Tek tick:

```
 timer: en erken girişi al -> finished ise at
        busy.exchange(true) zaten true -> skipped++
        değilse pool_.submit(şerit = oyun, work_in_turn)  (kuyruk ya da şerit dolu -> busy=false, skipped++)
        due+period'a yeniden kuyrukla (geride kaldıysa now+period; stopping ise now+5ms)
 work_in_turn : held_.left(oyun, bir saniyedir sıra yok mu?)? hayır (ve başlamıyor, durmuyorsa) -> skipped++; değilse work, sonra held_.spend(süre)
 work : ilk seferde: plugin erişimini bul, LoopMachine kur, "started" logla, step("start")
        stopping -> step("stop"), son bellek ücreti, finished
        bütçe yok -> skipped++
        değilse step("tick", son tick'ten beri geçen saniye)
 step : machine->step; before_data tembelce Transaction (step_limits) + HeldChanges açar
        Done + TX -> commit, realtime'ı bırak; commit hatası -> Crashed
        bütçe harca, usage ölçümü, metrics, loglar (loop başına en çok 20/sn)
        çökme -> errors++, strike (veritabanını beklediyse yok); OutOfMemory veya 5 strike -> give_up
```

Loglar: `Host::log` -> `logs_` (en çok 2000) -> periyodik `flush_logs` -> `logs::write(db, "loop", lines)`; istisna veya `false` (ScyllaDB yok) olursa satırlar geri konur.

## Durum ve nerede durur

- Bellek: `Instance` nesneleri (sayaçlar, rate, machine, bayraklar), `running_`, `queue_`, `budgets_`, `held_`, `logs_`. Derlenmiş kod sunucunun cache'indedir (`plugins::compiled`). Yeniden başlatmada hepsi kaybolur.
- Veritabanı: `loops` tablosu (name, tick_rate, source, graph, running, live_version, last_error, updated_at), `loop_versions` tablosu (sürüm satırları; `016_loops.sql` içindeki `ON DELETE CASCADE` ile loop'la birlikte silinir). `running = true`, `resume`'ın açılışta yeniden başlatmak için kullandığı işarettir.
- Log satırları: `logs` modülü üzerinden yazılır (ScyllaDB, o modülün dokümanına bak). Kullanım sayıları: `usage::meter()` üzerinden.
- Dosya: yok.

## Thread'ler ve kilitler

- Zamanlayıcı thread (`std::jthread`, `schedule`'ı çalıştırır), pool thread'leri (4, `kThreads`, kuyruk 1024; bir oyun 2'sini ve 128 bekleyen adım alır) ve API thread'leri (panel handler'ları).
- `mutex_` `queue_` ve `running_`'i korur. `budget_mutex_` `budgets_`'i, `log_mutex_` `logs_`'i korur. `held_`'in kendi mutex'i vardır. `turn_of`, sahibinin ve kendisinin değişiklikleri için her loop'a 64 mutex'ten birini verir; `mutex_`'ten önce alınır. Başka hiçbir kod ikisini birden tutmaz; `live()` `budget_mutex_`'i almadan önce `mutex_`'i bırakır.
- `Instance::busy`, `machine`, `strikes`, `started`, `log_lines` için gerçek kilittir: yalnızca `busy.exchange(true)`'yu kazanan pool işi onlara dokunur. Diğer alanlar atomiktir.
- Panel handler'ları `thread_connection()` kullanır, thread başına bir DB bağlantısı. Blocking route'lar bloklamaya izin verilen yerde çalışır.

## Nasıl bozulur ve toparlanır

- Betiğin `fail`'i çökme değildir. Zaman aşımı, hata veya reddedilen commit çökmedir: bir strike, sonraki iyi adımda sıfırlanır. Veritabanını çok uzun bekleyen (`plugins::step_limits`) ya da onu uzakta bulan adım kaybolur ve loglanır, strike sayılmaz (`TickResult::waited_for_data`); veriye hiç dokunmayan bir adım bunu fark etmez. Bu yüzden başlayamayan bir loop sonraki tick'inde yeniden dener.
- `OutOfMemory` veya 5 strike (`kMaxStrikes`): `give_up` `running = false` ve `last_error` yazar, böylece yeniden başlatma onu geri getirmez. O sırada başka bir sürüm çalışıyorsa hiçbir şey yazmaz.
- Bir loop'un kodu çalışırken sunucu ölür: açılış loop'u geri getirir. Bir gün içindeki ikinci ölümden sonra kod dinlenir (`core::crashes`): loop açık kalır, nedenini hatasında söyler ve dinlenme bitince kendiliğinden başlar (`Host::rest`).
- `work` içinde istisna: `give_up`. Machine kurulum hatası: `give_up`.
- Pool dolu: tick atlanır. Bütçe aşıldı ya da thread'lerde zaman kalmadı: tick atlanır. Sunucu geride: kaçan tick'ler yakalanmaz, atılır.
- Yeniden başlatma: `resume`, `running` ve `live_version` olan loop'ları yeniden başlatır; durdurulmuş oyun/hesaplar hariç.
- Plan düştü: `apply_plan` fazla loop'ları durdurur (en eskiler kalır), hızları düşürür ve önbelleğin diskteki, yeni planın üstünde kalan key'lerini atar.
- Log yazımı başarısız: satırlar `logs_`'a geri konur (sınırlı, fazlası atılır).
- `give_up` içindeki başarısız DB yazımı yalnızca `std::cerr`'e basılır.

## Güvenlik sınırları

- Güvendikleri: `auth::request_user`'dan gelen oturum kullanıcısı; veritabanı; plan.
- Kontrol ettikleri: her id SQL'den önce uuid biçiminde mi (`is_uuid`); oyun kullanıcıya ait mi (`games::find_game`); loop o oyuna ait mi; JSON content type ve nesne gövde; ad uzunluğu 64 ve `data::valid_key`; kaynak en çok 64 KiB; graf geçerliliği; tick rate plana göre; loop sayısı en çok 50; SQL her zaman parametreli.
- Kullanıcının Luau kodu plugin sandbox'ında çalışır: tick başına zaman bütçesi, bellek sınırı (`LoopMachine` üzerinden) ve yalnızca o oyunun veri erişimi (`find_access_by_id(..., "plugins")`).
- `test` route'unun değişiklikleri geri alınır (Transaction hiç commit edilmez, `HeldChanges` atılır).
- (unclear: `check_code` ve `panel_test` opsiyonel değerleri kontrolsüz dereference eder.)

## Performans limitleri

Tüm oyunlar için paylaşılan 4 pool thread'i, bir oyun için 2'si; 1024 kuyruklu iş, bir oyunun 128'i; bir oyun thread'leri bir saniyede kod süresinin on katı, beklemeler dahil 0,5 ile 2 sn tutar; tick rate en çok 60 (ve plan sınırı); tick süresi sınırı min(yarım periyot, 50 ms); start/stop/test 100 ms; oyun başına saniyelik CPU bütçesi plandan; loop başına saniyede 20 log satırı; 2000 bekleyen log satırı. Zamanlayıcı, sıralı kuyruklu tek thread'dir.

## Nasıl test edilir

- `backend/tests/e2e/server_code.py`: `test_loops` (route'lar, publish, rollback, çalıştırma, limitler) ve `small_loop` yardımcısı.
- `backend/tests/e2e/kumi.py`, `usage.py`, `billing.py`, `website.py`, `soak.py`, `faults.py`, `network.py` (`loops` yardımcısı): plan değişimi, kullanım ve hatalar üzerinden loop'lara dokunur (unclear: hangi ayrı durumlar).
- `SDKs/cli/test/cli.test.mjs`: CLI loop route'larını çağırır.
- Bu dosya için C++ birim testi bulunmadı; kullandığı payı ve kod cache'ini `shares_test.cpp` test eder.

## Nasıl eklenir / değiştirilir

1. Yeni panel route'u: anonim namespace'te `Response panel_x(const Request&)` yaz, `read_panel_call` ile başla, `add_routes` içinde `add("/api/game/loops/x", panel_x)` ile kaydet.
2. Limit değiştir: `loops.cpp` başındaki `k...` sabitini düzenle; plan limitleri `auth::Plan` içindedir, `jams::plan_of` onları oyunun game jam'inin ekledikleriyle verir.
3. Yeni JSON alanı: sütunu `ANSEKAI_LOOP_COLUMNS`'un SONUNA ekle, `panel_detail`'deki source/graph indekslerini (7, 8) kaydır, `loop_json`'da oku. Eski migration'ı asla değiştirme; şema için yenisini ekle.
4. Yeni faz veya tick girdisi: `plugins::Tick`'i genişlet, `Host::step`'te doldur, `Host::work`'ten yeni faz adıyla `step` çağır.
5. Yeni durumda loop durdur: durumu gören koddan `loops::stop_game` veya `stop_games_of` çağır.
6. CHANGELOG.md'de Unreleased altına bir satır ekle.
