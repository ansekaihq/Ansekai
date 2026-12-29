# backend-jams — bölüm 1

## Limitler ve yerler

#### `lifted(plan, extra)`
Üstünde `games.extra_limits` olan bir plan: `loops`, `loopTicks`, `roomTicks` ve `rooms`, her biri ikisinin yüksek olanı. `until` (1970'ten beri saniye) geçtiyse ya da okuyamadığı bir şeyse yalnız plan.

#### `plan_of(database, game_id)`
Bir oyunun ne yapabileceği: hesabının planı ve içinde olduğu jam. Loop ve oda route'ları bunu sorar, `rooms.cpp` zaten elindeki satırla `lifted` çağırır.

#### `ANSEKAI_GAME_OF_A_JAM(game)`, `games/games.hpp` içinde
Bir oyunun süren bir jam'in yerinde olup olmadığını söyleyen tek SQL parçası. Oyun limiti böyle bir oyunu saymaz ve asla kilitlemez.

#### `enter(database, jam_id, user_id)`
Bir hesaba jam'de yer verir, hem `join` hem kodla kayıt için. Jam'in satırını çağıranın transaction'ı bitene kadar tutar ve bir `Entry` döndürür: `In` (zaten içindeyse de), `Removed`, `Closed` (bitmiş ya da silinmiş de olabilir) ya da `Full`.

#### `has_place(database, jam_id, but = "")`
Bir jam'de yerinden az kişi olup olmadığı, `but` hesabı sayılmadan. Çağıran jam'in satırını tutar. Bilerek ayrı bir ifadedir: satırı bekleyen bir ifade hâlâ beklemeden önce kim varsa onu sayar.

#### `place_of(database, user_id, slug)`
Bir hesabın bir jam'deki yeri: jam ve içindeki oyun. Hesap jam'de değilse, çıkarıldıysa ya da jam bittiyse boştur. Silinen bir oyun yeri boş bırakır. Üyenin satırını tutar, böylece admin arada hesabı çıkaramaz. Sadece hesabın satırını tutan bir transaction içindir.

#### `put(database, user_id, jam_id, game_id)`
Oyunu bulunduğu yerden alır ve bu yere koyar. Jam yoksa plana döner. Sadece `jam_members` yazar, limitleri `settle` verir.

#### `write_limits(database, game_id)`
Bir oyunun `extra_limits` alanını bulunduğu yere göre yazar. `create_game` çağırır, böylece yeni bir oyunun limitleri baştan yerindedir, node'unda da.

#### `settle(database, user_id = "")`
Bir hesabın ya da herkesin oyunlarının limitlerini, sadece farklı oldukları yerde, hesabın satırını tutarak ve `games::apply_game_limit` ile birlikte yazar (yerinden çıkan oyun yeniden plana sayılır). `account_revision`'ı artırır ve `users.jams_unsettled` işaretini koyar. Transaction'dan sonra: `games::stop_locked_games`, `loops::apply_plan` ve node'ları, işaret ancak ondan sonra kalkar. İşareti duran bir hesap sonraki turda yeniden alınır. `until`, hiçbir limiti yükseltmeyen bir jam için de yazılır, böylece bitişi diğerleri gibi görülür.

#### `settle_soon()`, `run(stop)`
Main'in thread'i herkesi her dakika ve adminin değişikliğinden hemen sonra düzene koyar, sonra hediyeleri dağıtır ([`gifts::work`](#hediyeler)). Hediye bekleyen kişi kaldıkça ara vermeden sürer. Bitişten önce mail de atar: 45 günden uzun süredir jam'de olana 30 gün, iki haftadan uzun süredir olana 7 gün, son gün gelenler dışında herkese 1 gün kala. Node'da `end_here(database)` çağırır: jam'i biten oyunların loop'ları, main ortada yokken de plana döner. Mail oyunun adını ve ona ne olacağını söyler. Bitiş değişirse mailler yeniden gider.

#### `standing_of(database, user_id, plan)`
Panelin hesapla birlikte duyduğu: kaç yeri olduğu, oyunu olmayan yerler (`jamPlaces`) ve jam sürerken Plan sayfasında planın yerinde duran `custom`. İkisindeki limitler, oradaki bir oyunun sahip olduklarıdır. Oyun limiti olmayan ve limitleri jam'den yüksek bir plan jam'den bir şey almaz, o zaman `custom` null'dır.

#### `choice_of(database, user_id, plan, game_id)`
Bir oyunun ayarları için: `jam`, seçilecek `jams`, `planLimits` ve `planFull`. `GET /api/game` bunu panele giriş yapmış olana verir, bir program almaz. Main, jam'leri bilmeyen bir node'un cevabına bunu ekler.

## Kodlar

`new_code`, kimsenin karıştırmayacağı 31 işaretten on ikisini seçer, `written` her dördüncüden sonra tire koyar, `same_code` küçük harfi, tireyi ve boşluğu insanların yazdığı gibi kabul eder ve sabit zamanda karşılaştırır. `valid_slug` linkteki addır: küçük harf, rakam ve tire. `path_of` `/jam/<ad>?code=<kod>` yolunu kurar ve temiz olmayan her şey için boştur, böylece girişten sonra başka hiçbir yere gidilemez. `opened_by(database, slug, code)` kayıt içindir: jam açıksa, bitmemişse ve yeri varsa bu kodun açtığı jam'in id'si. Jam'in satırını transaction bitene kadar tutar. Çağıran hesabı açar ve aynı transaction'da `enter` çağırır, böylece bir jam yeri kadar hesap açar, aynı anda çok kişi gelse de.

## Hediyeler

`gifts.cpp`, `gifts.hpp` içinde bildirilir. Bir hediye `jam_gifts`'in bir satırıdır: plan ve ay ya da sent, herkes (`all`), jam'de oyunu olanlar (`game`) ya da tek kişi (`one`) için, hemen ya da `at_end`.

#### `gifts::work(database, stop)`
Zamanı gelenleri dağıtır, `run` çağırır: bitmemiş ve iptal edilmemiş hediyeler, jam'in sonunu bekleyenler de `ends_at` geçince. Bakiye sadece ödemeler açıkken. Her biri bir sayfa alır (`give_page`), böylece bütün bir jam'e verilen hediye tek kişininkini bekletmez. Bir sayfa dolduysa true.

#### `give_page(database, id, stop)`
`begun_at`'i, hediyenin zamanının gelip gelmediğine bir kez daha bakan tek bir ifadeyle yazar, ondan sonra iptal edilemez. Sonra o andan önce jam'de olan ve `jam_gift_people`'da satırı olmayan ya da bir dakikadan önce hata almış 50 kişiyi alır. Kimse kalmayınca `done_at` yazar.

#### `give(database, gift, user_id)`
Kişinin hâlâ jam'de olduğuna ve yasaklı olmadığına bir kez daha bakar, planı ya da bakiyeyi `jam:<hediye>:<hesap>` kaynağıyla verir ve sonucu maille birlikte yazar: `given`, `not_above` (bu plan ya da daha iyisi var), `banned`. Hata fırlatırsa `give_page` `failed` yazar ve denemeyi sayar, beşincisinden sonra bırakılır.

## itch.io

#### `slug_of(page)`, `look(slug)`
Bir jam adresindeki ad ve sayfasının söyledikleri: başlık ve oylamanın bitişi, oylama yoksa jam'in bitişi. Sayfa bu bilgilerle bir betik başlatır, bunlar için API yoktur. 403, `Problem::Blocked` demektir, route 409 `itch_blocked` verir ve admin jam'i elle yazar.

## Route'lar

| Route | Kim | Ne |
|---|---|---|
| `GET /api/jam?slug=` | herkes, adres başına dakikada 1200 | bir jam ne verir, insan alıyor mu, logosu ve sahnesi, bir de `members`: bu sunucudan kaç kişi katıldı, sadece bir sayı, kim oldukları asla |
| `GET /api/jam/logo?slug=` | herkes, aynı sayaç | logonun baytları |
| `GET /api/jams/shown` | herkes, aynı sayaç | ana sayfanın jam'leri, en çok altı, insan alanlar önce |
| `GET /api/jams` | bir hesap | katılabileceği ya da içinde olduğu jam'ler ve yerindeki oyun, planının limitleri ve oyun limiti |
| `POST /api/jams/join` | bir hesap, dakikada 10 | `{slug, code}`, henüz boş olan yerle `joined` döner |
| `POST /api/jams/game` | bir hesap, dakikada 10 | `{gameId, slug}`: bu oyun bu jam için. `slug` null ise plana döner |
| `POST /api/games` | bir hesap | `jam` varsa yeni oyun o jam'in yerine açılır |
| `GET /api/admin/jams`, `POST .../look`, `save`, `logo`, `code`, `delete` | admin | jam'ler, logoları ve kodları |
| `GET /api/admin/jams/members`, `POST .../member` | admin | kim içeride, çıkarma ve yeniden alma |
| `GET /api/admin/jams/gifts?id=` | admin | bir jam'in hediyeleri (`gifts`), en yenisi önce, kaç kişi aldı, atlandı ve alamadı. `balance`, bakiye verilip verilemeyeceğini söyler |
| `POST /api/admin/jams/gift` | admin | `{id, audience, plan, months}` ya da `{id, audience, cents}`, `one` için `userId`, diğerleri için `atEnd`. Hediyeyi döndürür, thread dağıtır |
| `POST /api/admin/jams/gift/cancel` | admin | `{giftId}`, başlamadığı sürece |

`POST /api/admin/jams/logo?id=` JSON değil, bir resmin baytlarını alır. Boş gövde logoyu kaldırır. `kLargeRequestPaths` içindedir, yoksa 16 KB'ın üstündeki her şey buraya gelmeden reddedilirdi.

`POST /api/jams/game` bir oyunu plandan ya da doğrudan başka bir jam'in yerinden taşır. O yerdeki oyun plana döner. Bu ya da `slug` null, planda yerinden bir fazla oyun bırakacaksa hiçbir şey değişmez ve cevap 409 `game_limit` olur; `game`, plana dönmesi gerekecek oyundur (oyunun kendisiyse null). Limitinin zaten üstünde olan bir hesap yine de yer değiştirebilir, bu sayıyı artırmaz.

`POST /api/jams/game` hataları: 400 `invalid_request`, 401 `not_signed_in`, 403 `account_suspended`, 404 `game_not_found`, 404 `unknown_jam` (içinde değil ya da bitti), 409 `game_limit`, 429 `too_many_requests`. `jam` ile `POST /api/games`: 404 `unknown_jam`, 409 `jam_place_taken`.

`join` hataları: `unknown_jam`, `jam_closed`, `jam_over`, `jam_full`, `removed`, `wrong_code`, `account_suspended`, `too_many_requests`.

`POST /api/admin/jams/gift` hataları: 400 `invalid_request`, `invalid_gift`, `invalid_amount`, `invalid_audience`, 404 `unknown_jam`, `unknown_member`, 409 `payments_off`, `jam_over` (beklenecek bir bitiş yok), `same_gift` (aynısı bir dakikadan kısa süre önce verildi). `gift/cancel`: 404 `unknown_gift`, 409 `gift_begun`.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| loop, loop tick'i, oda tick'i, oda | 20, 60, 128, 1000 | bir jam'in en çok verebileceği. Hepsi 0 ise jam sadece fazladan oyunu verir |
| yer | 1 ile 10000 | her jam için |
| `kMaxAbout`, `kMaxLogo` | 300 harf, 400 KB | jam hakkındaki satır ve logosu |
| `kMaxMonths` | 24 | bir hediyedeki plan ayı |
| `billing::kMinGiftCents`, `kMaxGiftCents` | 1 dolar, 1000 dolar | bir hediyede kişi başına bakiye |
| `kPage`, `ANSEKAI_GIFT_TRIES` | 50, 5 | bir hediyede tek seferde kaç kişi, hediyesi verilemeyen biri için kaç deneme |
| `ITCH_URL` | itch.io | testlerin kendi itch.io'su vardır |

## Dikkat edilmesi gerekenler

- Bir limit sadece kodun `plan_of` ya da `lifted` sorduğu yerde geçerlidir. Tek başına `find_plan` jam'leri bilmez.
- Bir hesabın oyunlarını planına göre sayan kod `games::plan_game_count` ya da `ANSEKAI_GAME_OF_A_JAM` kullanmalıdır.
- Bir jam bitince main, planda yeri olmayanı bir sonraki turunda kilitler, en geç bir dakika sonra. Limitler hemen biter.
- Bir oda açıldığı hızda kalır, jam bittikten sonra da. Sonraki oda planın hızında açılır.
- `jams.let_in`, 1.24.1'e kadar bir kodun açtığı hesapları sayardı. Artık hiçbir şey onu okumaz, sayı yerlerin kendisidir.
- `jam_members`'a her ekleme `enter` üzerinden gider. Başka bir giriş yolu da jam'in satırını tutmalıdır, yoksa yerden fazla kişi girer.
- `itch_accounts`, `jams.itch_jam_id`, `site_settings.itch_client_id` ve `jam_members`'ın itch.io sütunları, itch.io ile giriş yapılan 1.24.0'dan kalmadır. Artık hiçbir şey onları okumaz, o sürüme dönüş için dururlar. Jam'in sayfası değişince `itch_jam_id` silinir. Şimdi katılan herkes için `way` `code`'dur, eski satırlarda `game` olabilir.
- Eski bir node `jamGames`'i bilmez: jam'leri bütün sunucular bu sürümdeyken ekleyin.
