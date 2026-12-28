# backend-jams — bölüm 1

## Limitler ve yerler

#### `lifted(plan, extra)`
Üstünde `games.extra_limits` olan bir plan: `loops`, `loopTicks`, `roomTicks` ve `rooms`, her biri ikisinin yüksek olanı. `until` (1970'ten beri saniye) geçtiyse ya da okuyamadığı bir şeyse yalnız plan.

#### `plan_of(database, game_id)`
Bir oyunun ne yapabileceği: hesabının planı ve içinde olduğu jam. Loop ve oda route'ları bunu sorar, `rooms.cpp` zaten elindeki satırla `lifted` çağırır.

#### `ANSEKAI_GAME_OF_A_JAM(game)`, `games/games.hpp` içinde
Bir oyunun süren bir jam'in yerinde olup olmadığını söyleyen tek SQL parçası. Oyun limiti böyle bir oyunu saymaz ve asla kilitlemez.

#### `place_of(database, user_id, slug)`
Bir hesabın bir jam'deki yeri: jam ve içindeki oyun. Hesap jam'de değilse, çıkarıldıysa ya da jam bittiyse boştur. Silinen bir oyun yeri boş bırakır. Üyenin satırını tutar, böylece admin arada hesabı çıkaramaz. Sadece hesabın satırını tutan bir transaction içindir.

#### `put(database, user_id, jam_id, game_id)`
Oyunu bulunduğu yerden alır ve bu yere koyar. Jam yoksa plana döner. Sadece `jam_members` yazar, limitleri `settle` verir.

#### `write_limits(database, game_id)`
Bir oyunun `extra_limits` alanını bulunduğu yere göre yazar. `create_game` çağırır, böylece yeni bir oyunun limitleri baştan yerindedir, node'unda da.

#### `settle(database, user_id = "")`
Bir hesabın ya da herkesin oyunlarının limitlerini, sadece farklı oldukları yerde, hesabın satırını tutarak ve `games::apply_game_limit` ile birlikte yazar (yerinden çıkan oyun yeniden plana sayılır). `account_revision`'ı artırır ve `users.jams_unsettled` işaretini koyar. Transaction'dan sonra: `games::stop_locked_games`, `loops::apply_plan` ve node'ları, işaret ancak ondan sonra kalkar. İşareti duran bir hesap sonraki turda yeniden alınır. `until`, hiçbir limiti yükseltmeyen bir jam için de yazılır, böylece bitişi diğerleri gibi görülür.

#### `settle_soon()`, `run(stop)`
Main'in thread'i herkesi her dakika ve adminin değişikliğinden hemen sonra düzene koyar. Bitişten önce mail de atar: 45 günden uzun süredir jam'de olana 30 gün, iki haftadan uzun süredir olana 7 gün, son gün gelenler dışında herkese 1 gün kala. Node'da `end_here(database)` çağırır: jam'i biten oyunların loop'ları, main ortada yokken de plana döner. Mail oyunun adını ve ona ne olacağını söyler. Bitiş değişirse mailler yeniden gider.

#### `standing_of(database, user_id, plan)`
Panelin hesapla birlikte duyduğu: kaç yeri olduğu, oyunu olmayan yerler (`jamPlaces`) ve jam sürerken Plan sayfasında planın yerinde duran `custom`. İkisindeki limitler, oradaki bir oyunun sahip olduklarıdır. Oyun limiti olmayan ve limitleri jam'den yüksek bir plan jam'den bir şey almaz, o zaman `custom` null'dır.

#### `choice_of(database, user_id, plan, game_id)`
Bir oyunun ayarları için: `jam`, seçilecek `jams`, `planLimits` ve `planFull`. `GET /api/game` bunu panele giriş yapmış olana verir, bir program almaz. Main, jam'leri bilmeyen bir node'un cevabına bunu ekler.

## Kodlar

`new_code`, kimsenin karıştırmayacağı 31 işaretten on ikisini seçer, `written` her dördüncüden sonra tire koyar, `same_code` küçük harfi, tireyi ve boşluğu insanların yazdığı gibi kabul eder ve sabit zamanda karşılaştırır. `valid_slug` linkteki addır: küçük harf, rakam ve tire. `path_of` `/jam/<ad>?code=<kod>` yolunu kurar ve temiz olmayan her şey için boştur, böylece girişten sonra başka hiçbir yere gidilemez. `lets_in`, ön kayıt açıkken bir kodun kapıyı açıp açmadığını söyler: jam açık, bitmemiş ve yeri var, bu yolla da yerinden az kişi almış. `came_in`, hesap açıldıktan sonra bir kişi daha sayar.

## itch.io

#### `slug_of(page)`, `look(slug)`
Bir jam adresindeki ad ve sayfasının söyledikleri: numara, başlık ve oylamanın bitişi, oylama yoksa jam'in bitişi. Sayfa bu bilgilerle bir betik başlatır, bunlar için API yoktur. 403, `Problem::Blocked` demektir, route 409 `itch_blocked` verir ve admin jam'i elle yazar.

#### `sent_a_game(jam_id, account)`
Hesap `itch.io/jam/<numara>/entries.json` içinde mi: oyunu yükleyen olarak (numarasıyla) ya da başkalarıyla yapan biri olarak (sayfasının adresiyle). itch.io bu listeyi belgelemez. Okunamazsa cevap boştur ve sadece kodlar çalışır.

#### `sign_in_url`, `account_of`
Gizli anahtar olmadan, PKCE'li authorization code akışı. Token tek bir soru için, kim olduğu için kullanılır ve unutulur.

## Route'lar

| Route | Kim | Ne |
|---|---|---|
| `GET /api/jam?slug=` | herkes, adres başına dakikada 1200 | bir jam ne verir, insan alıyor mu, logosu ve sahnesi, bir de `members`: bu sunucudan kaç kişi katıldı, sadece bir sayı, kim oldukları asla |
| `GET /api/jam/logo?slug=` | herkes, aynı sayaç | logonun baytları |
| `GET /api/jams/shown` | herkes, aynı sayaç | ana sayfanın jam'leri, en çok altı, insan alanlar önce |
| `GET /api/jams` | bir hesap | katılabileceği ya da içinde olduğu jam'ler ve yerindeki oyun, itch.io hesabı, planının limitleri ve oyun limiti |
| `POST /api/jams/join` | bir hesap, dakikada 10 | `{slug, code}`, henüz boş olan yerle `joined` döner |
| `POST /api/jams/game` | bir hesap, dakikada 10 | `{gameId, slug}`: bu oyun bu jam için. `slug` null ise plana döner |
| `POST /api/games` | bir hesap | `jam` varsa yeni oyun o jam'in yerine açılır |
| `GET /api/itch/start`, `/callback` | bir hesap | itch.io üzerinden yol, `/dashboard/jams`'te biter |
| `POST /api/itch/unlink` | bir hesap | süren bir jam'in içindeyken olmaz |
| `GET /api/admin/jams`, `POST .../look`, `save`, `logo`, `code`, `delete`, `itch` | admin | jam'ler, logoları ve kodları, bir de itch.io'daki uygulama |
| `GET /api/admin/jams/members`, `POST .../member` | admin | kim içeride, çıkarma ve yeniden alma |

`POST /api/admin/jams/logo?id=` JSON değil, bir resmin baytlarını alır. Boş gövde logoyu kaldırır. `kLargeRequestPaths` içindedir, yoksa 16 KB'ın üstündeki her şey buraya gelmeden reddedilirdi.

`POST /api/jams/game` bir oyunu plandan ya da doğrudan başka bir jam'in yerinden taşır. O yerdeki oyun plana döner. Bu ya da `slug` null, planda yerinden bir fazla oyun bırakacaksa hiçbir şey değişmez ve cevap 409 `game_limit` olur; `game`, plana dönmesi gerekecek oyundur (oyunun kendisiyse null). Limitinin zaten üstünde olan bir hesap yine de yer değiştirebilir, bu sayıyı artırmaz.

`POST /api/jams/game` hataları: 400 `invalid_request`, 401 `not_signed_in`, 403 `account_suspended`, 404 `game_not_found`, 404 `unknown_jam` (içinde değil ya da bitti), 409 `game_limit`, 429 `too_many_requests`. `jam` ile `POST /api/games`: 404 `unknown_jam`, 409 `jam_place_taken`.

`join` hataları: `unknown_jam`, `jam_closed`, `jam_over`, `jam_full`, `itch_needed`, `itch_used`, `removed`, `no_game`, `wrong_code`, `itch_unreachable`, `account_suspended`, `too_many_requests`.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| loop, loop tick'i, oda tick'i, oda | 20, 60, 128, 1000 | bir jam'in en çok verebileceği. Hepsi 0 ise jam sadece fazladan oyunu verir |
| yer | 1 ile 10000 | her jam için |
| `kMaxAbout`, `kMaxLogo` | 300 harf, 400 KB | jam hakkındaki satır ve logosu |
| `kFresh`, `kStale` | 2 dakika, 1 saat | itch.io listesi ne kadar geçerli, cevap vermezken ne kadar |
| `kRestAfterFailure` | 30 sn | itch.io cevap vermeyince hemen ardından kimse onu beklemez |
| `ITCH_URL`, `ITCH_API_URL` | itch.io | testlerin kendi itch.io'su vardır |

## Dikkat edilmesi gerekenler

- Bir limit sadece kodun `plan_of` ya da `lifted` sorduğu yerde geçerlidir. Tek başına `find_plan` jam'leri bilmez.
- Bir hesabın oyunlarını planına göre sayan kod `games::plan_game_count` ya da `ANSEKAI_GAME_OF_A_JAM` kullanmalıdır.
- Bir jam bitince main, planda yeri olmayanı bir sonraki turunda kilitler, en geç bir dakika sonra. Limitler hemen biter.
- Bir oda açıldığı hızda kalır, jam bittikten sonra da. Sonraki oda planın hızında açılır.
- `jam_members.itch_id` katıldığı andaki gibi kalır, hesap sonradan başka birine bağlanabilir.
- Eski bir node `jamGames`'i bilmez: jam'leri bütün sunucular bu sürümdeyken ekleyin.
