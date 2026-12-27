# backend-plugins: modül dizini

Dil: Türkçe. İngilizce sürüm: [../../en/backend-plugins/README.md](../../en/backend-plugins/README.md).
Modülün mimarisi (akışlar, thread'ler, hatalar, tarifler): [backend/src/plugins/ARCHITECTURE.tr.md](../../../backend/src/plugins/ARCHITECTURE.tr.md).

## Bu modül nedir, basitçe

**Ansekai** bir oyun backend'idir. Oyun sahibinin sunucuda çalışacak koda ihtiyacı olur. Ansekai de ona küçük programları **Luau** ile yazdırır (Roblox'un yaptığı, hızlı ve sandbox içinde çalışan bir Lua türü). Bu programlara **plugin** denir. Bir plugin üç çeşit **handler** (işleyici) kaydedebilir:

- `rpc`: oyun istemcisi onu adıyla çağırır (uzaktan fonksiyon gibi).
- `hook`: bir şey olunca çalışır, örneğin `player.signed_in`.
- `job`: her N saniyede bir çalışır.

**Loop**, adımlar arasında canlı kalan daha büyük bir script türüdür; `start`, `tick`, `stop` evreleri vardır. **Room** (oda), bir loop'un yürüttüğü oyunun tek bir canlı maçıdır ("room template" onun kodudur). Oda kodu ayrıca `join`, `leave`, `message` ve `cheat` olaylarını da duyar. **Kumi** görsel script katmanıdır; grafikleri bu modüle gelmeden önce Luau'ya çevrilir.

Bu modül (`backend/src/plugins` ve `backend/include/ansekai/plugins`) **plugin makinesidir**. Dört iş yapar:

1. Luau'yu derler ve sıkı limitlerle (bellek, süre, sunucu çağrısı sayısı) kilitli bir sandbox'ta çalıştırır. Koda `ansekai` API'sini verir (Player Data, realtime, storage, cache, rooms, mail, physics, odanın kendisi).
2. Panelin (yönetim sitesi) ve oyun istemcilerinin plugin'leri yönetmek ve çağırmak için kullandığı HTTP route'larını sunar. Hook ve job'ları küçük bir thread havuzunda çalıştırır.
3. Odalara üç ek verir: fizik (3D için Jolt, 2D için Box2D), oyunculara küçük değişiklikler olarak giden ortak durum tablosu (`Replica`) ve gecikme telafisi için vuruş şekillerinin kısa geçmişi (`History`).
4. Fizik belleğini, onu isteyen makinenin hesabına sayar.

Karşılaşacağın diğer kelimeler: **Main** merkezi sunucudur, **node** oda barındıran ek sunucudur, bir oyunun **home**'u oyunun veritabanını tutan sunucudur, **remote room** home olmayan bir node'daki odadır (veri çağrıları home'a gider). **Tsunagi** her şeyin altındaki io_uring ağ motorudur, **Kura** `ansekai.storage`'ın arkasındaki nesne deposudur. Fizik dosyalarındaki **world** bir fizik dünyasıdır (yerçekimi altındaki cisimler); **sync** istemcilerin nesne oynattığı, sunucunun kontrol ettiği fizik senkron özelliğidir.

## Sistemde nerede durur

```
Panel editörü ---HTTP---> plugins/routes.cpp ---compile/inspect/run---> plugins/vm.cpp
Oyun istemcisi --HTTP---> players/routes.cpp -> plugins::client_call --> (aynı)
players/routes.cpp (giriş) -> plugins::fire     --havuz thread'i-------> (aynı)
main.cpp tick "jobs"       -> plugins::run_due_jobs -> havuz ----------> (aynı)
loops/loops.cpp, rooms/rooms.cpp, rooms/routes.cpp -> LoopMachine (vm.cpp)
rooms/network.cpp -> compile + run (remote odalar için iki dahili script)
rooms/rooms.cpp   -> History / Replica / physics::open_room_*  (oda ekleri)

vm.cpp şunları çağırır: data, db, cache, realtime, rooms, storage, game_mail, usage (CPU sayacı),
                        physics (physics.cpp, physics2d.cpp), replica, history
```

Kimin çağırdığı grep ile kontrol edildi: `main.cpp` `add_routes` ve `run_due_jobs` çağırır; `players/routes.cpp` `fire`, `call_access`, `lane_of` ve `client_call` çağırır.

## Dosya, ne tutar, nerede anlatılır

| Dosya | Ne tutar | Nerede |
|---|---|---|
| `backend/include/ansekai/plugins/code_cache.hpp` | `CodeCache` ve `compiled`: plugin, loop ve odaların derlenmiş kodu | [bölüm 1](part-1.md#dosyalar) |
| `backend/src/plugins/code_cache.cpp` | Sunucunun önbelleği (128 MB kod) | [bölüm 4](part-4.md#dosyalar) |
| `backend/include/ansekai/plugins/history.hpp` | Oda geçmişinin tipleri ve sınıfı (vuruş şekillerinin son karelerinden halka) | [bölüm 1](part-1.md#dosyalar) |
| `backend/src/plugins/history.cpp` | Geçmiş halkası, şekil matematiği (ışın, süpürme, örtüşme), `ansekai.history` Lua fonksiyonları | [bölüm 1](part-1.md#dosyalar) |
| `backend/include/ansekai/plugins/physics.hpp` | Fizik yapıştırıcısının arayüzü: `Host`, `Tree`, `open*` fonksiyonları, `Paying`, limitler | [bölüm 1](part-1.md#dosyalar), [bölüm 2](part-2.md#dosyalar) |
| `backend/include/ansekai/plugins/replica.hpp` | Oda durum tablosu, paket baytları, `Viewer`, `Replica` | [bölüm 1](part-1.md#dosyalar), [bölüm 2](part-2.md#dosyalar) |
| `backend/include/ansekai/plugins/routes.hpp` | Dışa açık giriş noktaları: `add_routes`, `call_access`, `lane_of`, `client_call`, `fire`, `run_due_jobs` | [bölüm 1](part-1.md#dosyalar), [bölüm 3](part-3.md#dosyalar) |
| `backend/include/ansekai/plugins/vm.hpp` | Luau makinesi arayüzü: `compile`, `inspect`, `run`, `LoopMachine`, `RoomLink`, sonuçlar | [bölüm 1](part-1.md#dosyalar), [bölüm 4](part-4.md#dosyalar) |
| `backend/include/ansekai/plugins/step_time.hpp` | 2B ya da 3B bir dünyanın bir adımının süresi: `StepTime` | [bölüm 2](part-2.md#dosyalar) |
| `backend/include/ansekai/plugins/physics_step.hpp` | İki tür Jolt dünyasının katmanları ve bir adımın süresini nasıl sordukları: `Layers`, `LayerVsBroadPhase`, `LayerPairs`, `ContactTime` | [bölüm 2](part-2.md#dosyalar) |
| `backend/src/plugins/physics.cpp` | `ansekai.physics` olarak Jolt 3D, ayrıca `ansekai.room.world` ve `ansekai.room.sync` | [bölüm 2](part-2.md#dosyalar) |
| `backend/src/plugins/physics2d.cpp` | `ansekai.physics2d` olarak Box2D 2D | [bölüm 2](part-2.md#dosyalar) |
| `backend/src/plugins/physics_memory.cpp` | İki motorun kullandığı sayan ayırıcı (`Paying`, `allocate`, `release`) | [bölüm 2](part-2.md#dosyalar) |
| `backend/src/plugins/replica.cpp` | `Replica` verisi ve delta mantığı, `ansekai.room.state` fonksiyonları | [bölüm 2](part-2.md#dosyalar) |
| `backend/src/plugins/routes.cpp` | Panel route'ları, istemci route'u, `execute`, hook, job, thread havuzu | [bölüm 3](part-3.md#dosyalar) |
| `backend/src/plugins/vm.cpp` | Sandbox'lı makine, tüm `ansekai` API'si, limitler, `compile`/`inspect`/`run`, `LoopMachine` | [bölüm 4](part-4.md#dosyalar) |

Her bölümde ayrıca "Ayarlar, sabitler ve limitler" ([1](part-1.md#ayarlar-sabitler-ve-limitler), [2](part-2.md#ayarlar-sabitler-ve-sınırlar), [3](part-3.md#ayarlar-sabitler-ve-limitler), [4](part-4.md#ayarlar-sabitler-ve-sınırlar)), "Isıran noktalar" ([1](part-1.md#isıran-noktalar), [2](part-2.md#dikkat-edilecek-noktalar), [3](part-3.md#isıran-şeyler), [4](part-4.md#dikkat-edilmesi-gerekenler)) ve "Nasıl değiştirilir" ([1](part-1.md#nasıl-değiştirilir), [2](part-2.md#nasıl-değiştirilir), [3](part-3.md#nasıl-değiştirilir), [4](part-4.md#nasıl-değiştirilir)) bölümleri var.

Bölümlerin kısa özeti:

- [bölüm 1](part-1.md): altı başlık dosyası ve `history.cpp`.
- [bölüm 2](part-2.md): `physics.cpp`, `physics2d.cpp`, `physics_memory.cpp`, `replica.cpp`.
- [bölüm 3](part-3.md): `routes.cpp`.
- [bölüm 4](part-4.md): `vm.cpp` ve `code_cache.cpp`.

## Temel kavramlar

- **Machine (makine)**: bellek limiti olan tek bir Luau VM'i. Tek seferlik çalıştırma yeni bir makine kurar ve atar. `LoopMachine` bir makineyi canlı tutar.
- **Handler**: script'in kaydettiği fonksiyon (`ansekai.rpc`, `ansekai.on`, `ansekai.every`). `kind:name` anahtarıyla bulunur.
- **Kodun tepesi**: hiçbir handler'ın içinde olmayan kod. Handler'ları kaydetmek için bir kez çalışır, veritabanına erişimi yoktur.
- **Outcome (sonuç)**: bir çalıştırmanın nasıl bittiği: `Done`, `Failed` (script `ansekai.fail` çağırdı), `TimedOut`, `OutOfMemory`, `Crashed`.
- **Bir çalıştırma, bir transaction**: `execute` yalnızca `Done` ise ve dry run değilse commit eder. Realtime değişiklikleri commit'e kadar tutulur.
- **Version (sürüm)**: kaynağın yayınlanmış bir kopyası. Bir sürüm hiç değişmez, bu yüzden bytecode'u plugin, loop ve odaların ortak önbelleğinde numarasıyla tutulur (`plugins::compiled`, 128 MB; en uzun süre kullanılmayan önce gider).
- **Lane (şerit)**: thread havuzunda bir oyunun hook'ları ya da job'ları; böylece tek oyun kuyruğu dolduramaz ve job'ları hook'larının yerini almaz.
- **Replica**: oyunculara delta olarak giden oda durum tablosu. Değişiklik numarası (`seq`) ve oyuncu başına `Viewer` vardır.
- **History**: bir atışın yapıldığı ana vuruş şekillerini geri sarmak için kullanılan sabit kare halkası.
- **Paying**: fizik ayırıcısına hangi makinenin hesabına yazacağını söyleyen küçük bekçi nesne.
- **Remote room sırası**: remote odada aynı anda yalnızca tek handler home'dan Player Data bekleyebilir.

## Yeni gelen için okuma sırası

1. Bu README, sonra [ARCHITECTURE.tr.md](../../../backend/src/plugins/ARCHITECTURE.tr.md)'nin ilk iki bölümü.
2. [bölüm 4](part-4.md): makine. Diğer her şey ona kod verir. "Baştan sona nasıl çalışır" bölümünü, sonra sabitleri oku.
3. [bölüm 3](part-3.md): kod içeri nasıl girer (panel ve istemci route'ları), hook ve job'lar nasıl kuyruğa girer. `execute`'u dikkatle oku.
4. [bölüm 1](part-1.md): başlık dosyaları, böylece dışa açık sözleşmeleri bilirsin (önce `vm.hpp`).
5. [bölüm 2](part-2.md): önce oda durumu (`replica.cpp`), sonra fizik; ikisini de sadece odalar ve isteyen plugin'ler kullanır.
6. Nişancı oyunlarında çalışırken geçmiş (gecikme telafisi) için yine [bölüm 1](part-1.md).
7. Normal bir değişikliğin şeklini görmek için "Nasıl değiştirilir" bölümleri.
