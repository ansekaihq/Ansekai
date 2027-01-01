# backend-office — bölüm 1: kağıtlar, kurallar ve arayı kapatmak

## Bu bölüm nedir

Bir ağın main'inin hangi makine olduğunu bilen ve bir main'i kopyadan geri getiren kod: `office/rules`, `office/papers`, `office/round`, `office/restore` ve ödemelerin Paddle'a soran kısmı, `billing/catch_up`. Kelimeler ve resim [README](README.md) içinde.

## Dosyalar

### rules.cpp: kurallar

Namespace `ansekai::office::rules`. Veritabanı, ağ ve saat yok: zamanı çağıran, saniye olarak verir.

#### `struct Paper`, `read_paper(text)`
Kök anahtarın imzaladığı: `network`, main'in adı `name`, `key` (Ed25519, hex), `number`, `made_at`, `copy_at`. Bir alan eksikse, numara 2'den küçük ya da bir milyardan büyükse, anahtar bir anahtar değilse, metin 2 KB'tan uzunsa ya da içinde `"paper": "ansekai-office"` yoksa `read_paper` hiçbir şey vermez. Kök anahtar sürüm anahtarlarının listelerini de imzalar, hiçbiri kağıt yerine geçmez.

#### `newer(one, other)`
Yüksek numara kazanır. Aynı numaralı ikisinden sonra yapılan, o da aynıysa anahtar belirler; böylece her sunucu aynı sonuca varır.

#### `struct Runs`, `heard_twice(runs, run, before, now, silent)`
Bir main'in her başlangıcının rastgele bir adı vardır, `run`, ve önceki sekizini söyler, `before`. Bir node en son duyduğu başlangıcı hatırlar. Sonraki başlangıç onu saymak zorundadır. Saymayan ya da yerine başkası geçmişken yeniden konuşan bir başlangıç, iki makinenin aynı diskin kopyalarıyla çalıştığı anlamına gelir: cevap ikisi için de doğrudur ve `silent` süresinin iki katı kadar öyle kalır. Diğeri `silent` (üç soru) kadar sustuktan sonra her başlangıca inanılır.

#### `struct Said`, `says_yes(said, number)`
Bir üyenin cevabı evet mi: cevap verdi, soranı kontrol etti (`proven`), ikinci bir makine duymuyor ve daha yüksek bir numara bilmiyor. Böyle bir route'u olmayan bir sürüm (`older`) evettir.

#### `may_send(members, yes)`, `may_charge(members, yes)`
Göndermek için bir evet, ücret almak için üyelerin yarıdan fazlası gerekir. İkiye bölünmüş bir ağın iki yarısı asla aynı anda ücret alamaz. Başka üyesi olmayan bir main ikisini de yapabilir.

#### `compare_games(here, there, since)`
`here` main'in bildiği oyunlar, `there` her node'un tuttuğunu söyledikleri. Verdikleri: `back` (burada bilinmeyen, tek bir node'un tuttuğu), `twice` (iki node'un sahiplendiği ya da burada başkasının olan kimlik veya anahtar), `deleted` (evi silmiş), `missing` (evi bilmiyor) ve `before` (burada bilinmeyen ve `since`'ten eski: sahibinin kapattığı bir hesapta olduğu gibi, kopya yapılmadan önce main'de silinmişti ve geri gelmez). Bir node yalnızca evi olduğu oyunlar için konuşur.

### papers.cpp: main kim

Namespace `ansekai::office::papers`, bir de `ansekai::office::number(database)`: bir main'de kendi numarası, bir node'da bildiği en yüksek numara.

#### `start(database)`
Migration'lardan ve bir port açılmadan önce çalışır; bu yüzden yalnızca her sürümde olan sütunları okur ve `office` şeması olmadan da çalışır. Kağıtları yükler, veritabanının yanındaki dosyada daha yeni bir kağıt varsa onu alır ve her üyeye bir kez sorar. Ondan sonra `closed()` bu sunucunun neden main olmadığını söyler ya da hiçbir şey söylemez. `is_closed()` aynı şeyi evet ya da hayır olarak verir ve her istekte sorulacak kadar hızlıdır. `note_start` migration'lar bitince bu başlangıcı yazar.

#### `look_around(database)`
Aynı soru, dakikada bir. Bir cevap yalnızca sunucuyu bu main kendisi kabul ettiyse sayılır (`counts`), yani `network_members` içinde bir sırrı varsa: gossip'in getirdiği bir ada kağıt söylenir ama sözü sayılmaz. "Too few servers say that this is the main" (on sorudan sonra) ve "Two machines run as the main of this network" uyarılarını da açar ve kapatır.

#### `may_send()`, `may_charge(database)`
`may_send` bir üyenin en son ne zaman evet dediğine bakar ve hızlıdır. `may_charge` şimdi sorar ve başlangıçtan sonraki ilk iki soruda hayır der.

#### `signing_key(member)`, `order_key()`
Main'in biletlerinin anahtarı (`network/homes.cpp`). Bir üye kağıdı bildikten sonra ona giden biletler kağıttaki anahtarla imzalanır (`office.told`), `order_key` ise bir sunucunun biletleri kontrol ettiği anahtardır. Boşsa kağıdı olmayan bir ağdaki gibi biletlerin anahtarı geçerlidir. `forget(database, member)` çıkarılan bir üye hakkında bilineni siler.

#### `proof_of(text)`, `proven(proof, text)`
Gossip anahtarlarını taşıyan cevap için, bir metnin üzerine kağıdın anahtarıyla atılan imza. Bir kağıt bilen sunucu, imzası olmayan cevabı reddeder.

#### `shown()`, `hear(paper)`
En yüksek kağıdın başkalarına verilen hali ve birinin gösterdiği kağıt. Bir node, gossip anahtarlarını sorarken kağıdını da koyar; böylece eski bir main yenisini her node'dan duyar.

#### `take(database, body, signature, private_key)`
Bir kağıdı bu sunucunun kağıdı yapar. Kök anahtar imzalamadıysa, başka bir ağın ya da main'inse, yanındaki anahtar kağıtta yazan değilse ya da veritabanı aynı veya daha yüksek bir numara biliyorsa hata verir.

#### `count_money`, `keep_money`, `older_database`, `take_money`
`office.here.money` her ücrette ve Paddle'ın her olayında artar, `/var/lib/ansekai/office.json` aynı sayıyı alır; bir ücrette karta dokunulmadan önce. Bir başlangıçta dosyadaki sayı daha büyükse biri sunucunun altına daha eski bir veritabanı koymuştur.

#### `said(database)`
`ansekai --office` komutunun yazdığı: `number`, `name`, `role`, `paper` (alanları, `body` ve `signature` ile ya da null), `closed`, `why`.

#### `POST /api/network/office/state` route'u
Gövde: `network` ve soranın elindeki `paper`, `signature`; bir main ayrıca `name`, `number`, `run`, `before`, `time`, `proof` ekler. Cevap: `number`, `paper`, `signature`, `proven`, kanıtlanmış main için `twice`. `X-Ansekai-Network-Key` içinde ağın anahtarıyla soran ya da kanıtlanmış main ayrıca `name`, `role`, `heardAt` (saniye, main'in ne zaman duyulduğu), `out` (çıkarılan adlar), `members`, `cameBack` alır. Başka bir ağ için soruya `409 another_network`.

### round.cpp: arayı kapatmak

Namespace `ansekai::office::round`.

#### `begin(database)`
Migration'lardan sonra: bu başlangıcı yazar, daha eski bir veritabanı var mı bakar ve kimse evet demediği sürece başlangıçtan önceki e-postaları erteler.

#### `run(stop)`
Thread. Dakikada bir üyelere sorar (`papers::look_around`), biri evet deyince e-postaları bırakır, kopyadan gelen bir node'u karşılar ve bekleyen parçaları yapar. `ask_holds` bir sunucuya bütün oyunlarını sorar: sonuncusu dışında her sayfa dolu olmalıdır ve hepsi iki soru arasındaki sürede gelmelidir. Ardından, zamanı geldiyse üyelere yeniden sorulur.

#### `may_tell(database, user_id, server)`
Bir node şu an bir hesabı duyabilir mi: o node ne tuttuğunu söylemeden önce ve hesap `office.apart` içindeyken duyamaz.

#### `catch_up_since(database, copy_at)`, `renew_numbers(database, drop_mails)`
Kopyadan gelen bir veritabanına gerekenler: her sequence bir milyon artar, bekleyen e-postalar bırakılır (oyunlarınki belirsiz sayılır, böylece e-postalarına ad veren kod hiçbirini iki kez göndermez), ücretler tutulur ve parçalar bekler. Bir node yalnızca yeni numaralar alır.

#### `again(database)`
Bütün parçalar yeniden bekler ve ücretler tutulur, `--gap` ile bir hesap geri geldikten sonra olduğu gibi.

#### Route'lar
Bir node'da `POST /api/network/office/holds`, main'in tam bunun için verdiği biletle: oyunları ve sahipleri, her seferinde bin tane. `GET /api/admin/network/office`: `number`, `madeAt`, `copyAt`, `held`, `parts`, `apart`, `unaware`. `POST` bir `action` ile: `again`, `charge` (belirsiz bir şey olsa da ücretleri bırak), `send` (hiç cevap almamış bir ücret), `ours` ve `theirs` (`apart` içindeki bir hesap), `close`. Paraya ya da bir hesaba dokunanlar adminin kodunu bekler (`site/critical.cpp`).

### restore.cpp: komut satırı

#### `after(config, migrations)`
`ansekai --after-restore`. `ANSEKAI_ROOT_PATH` içindeki `restoring` klasörünü okur: `kind` (`main`, `node` ya da `move`), `name`, `network` (ağın kimliği), `copy`, `copyAt`, `out`, `signOut`, `heardAt`, `at` (birinin başladığı an, yoksa şimdi) içeren `restore.json`, bir main için `paper.json`, `paper.json.sig` ve `paper.key`. Klasör ve dosyaları sunucunun kullanıcısı tarafından okunabilir olmalıdır. Sunucu, kendisinin daha sonraki ömrü olur (`site_settings.life`). Kök anahtarı olmayan bir main'in kağıdı yoktur ve üye olarak imzaladığı çifti korur, önceki makine onu bundan tanır. Veritabanına başka biri bağlıysa, veritabanı başka bir sunucunun ya da türünse ve `secret.key` kopyanınki değilse reddeder. `{"ok": true, "did": [...], "byHand": [...]}` ya da `{"ok": false, "why": "..."}` yazar. `byHand` içinde main'de `closed`, node'da `players` durur, `copyAt` ve `days` ile: kopyadan beri silinen herkes yeniden oradadır ve başka hiçbir sunucu adlarını söyleyemez. `signOut` ile bir node'da ne oturum ne de ağın anahtarları kalır, `setup_done` false olur ve `byHand` içinde `joins` durur.

#### `gap(config, file, lines)`
Kapalı main'de `ansekai --gap`, kopyadan beri orada yapılanları JSON olarak listeler. Şimdiki main'de `ansekai --gap <dosya>` bunlardan neyin eksik olduğunu gösterir, `ansekai --gap <dosya> 1,4` o satırlardaki hesapları ve oyunları alır. Engeller, planlar ve bakiye yalnızca söylenir, admin tarafında yapılır. Listede daha düşük limitler (`limit`, devralmak onu asla yükseltmez) ve `accounts` de vardır: kopyadan önce orada olan ve hâlâ duran herkesin id'si. Aralarında olmayan o zamandan beri kapatılmıştır; `print_closed` adlarını yazar, kimseyi silmez.

### billing/catch_up.cpp: para

Namespace `ansekai::billing::catch_up`.

#### `struct Paid`, `paid_of(transaction)`
Paddle'ın bir işleminin kullanım ücreti olarak hali: vergisiz tutarı, ayları ve 1.27.0'dan beri ücretin ve görevin numarası; bunlar her satırın `custom_data`'sı olarak gider (`mark_of`). Yoksa ay, satırın sözlerinden okunur (`words_of`, `month_in`). İptal edilenler ücret sayılmaz.

#### `same_charge(charges, paid)`
Tutarı uyuyorsa ve henüz ödemesi yoksa, ödemenin adını verdiği ücret. Ad yoksa o tutardaki en eskisi.

#### `write_down(database, user_id, paid)`
Ücreti ödenmiş olarak işaretler ya da aylarıyla yeni bir tane ekler: borç ay ay sayıldığı için kimse onu yeniden borçlanmaz. Webhook da, bundan önceki main'in istediği bir ödeme için bunu kullanır.

#### `events(database, since)`, `charges(database, since)`
Paddle'ın listelerini sayfa sayfa gezer. Sonuna kadar okunamayan bir liste, parçayı Paddle'ın sözleriyle bekler halde bırakır. Olaylar `since`'ten dört gün öncesinden istenir (`kDelivery`): Paddle birini söylemeyi üç gün dener, eski bir olay kopyadan sonra duyulmuş olabilir. Bir hesap yalnızca Paddle müşterisini de `since`'ten sonra aldıysa geri gelir: daha eski olup kopyada olmayan biri kapatılmıştı. Biri bu arada aynı e-postayla yeniden kaydolduysa müşteri, aboneliği ve bakiyesi o hesabın olur.

#### `held()`, `buying_rests()`, `read(database)`, `let_go(database)`, `send_again(database, charge)`
Ücretler bekliyor mu, satın almalar olayları bekliyor mu ve ikisinin sonu.

### deploy/paper.sh

Sahibin bilgisayarında `paper.sh make <restore.json> <en yüksek numara>`. `restore.json`'ın her alanını kontrol eder (ağın kimliği olan `network` gerekir), yeni bir anahtar yapar ve `release-keys.sh`'ın kök anahtarıyla imzalar. Numara, kendisine söylenen ya da kendisinin verdiği en yüksek numaranın iki fazlasıdır; kök anahtarın yanındaki `office-number` içinde durur.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `ANSEKAI_OFFICE_CHECK` | 60 | iki soru arasındaki saniye |
| `ANSEKAI_OFFICE_FILE` | `/var/lib/ansekai/office.json` | veritabanının yanındaki dosya |
| `ANSEKAI_ROOT_KEY` | `/etc/ansekai/root.pub` | kök anahtarın açık yarısı |
| `kSilentPeriods` | 3 | başka bir başlangıca inanılmadan önce kaçırılabilecek soru |
| `kSettlePeriods` | 2 | başlangıçtan sonra ücret alınmayan soru |
| `kTellAfter` | 10 | uyarıdan önce yeterli cevap gelmeyen soru |
| `kStrangers` | dakikada 30 | ağın anahtarı olmayan bir adresin soruları |
| `kStep` | 1.000.000 | yeni satırların numaralarının atladığı kadar |
| `kMostBack` | 1000 | bir node'un kendiliğinden geri gelen oyunları |

## Isıran şeyler

- `start` migration'lardan önce çalışır: oradaki bir sorgu yalnızca her eski sürümde olanı kullanabilir.
- `root.pub`'ı olmayan bir node kağıdı alamaz. Biletlerin anahtarıyla devam eder ve cevabı evet sayılmaz.
- Eski main'in ve şimdikinin numaraları `office.papers` içinde yan yana durur: özel anahtarı olan satır kendi kağıdıdır.
- `may_charge` cevap vermeyen bir üyeyi altı saniyeye kadar bekler. Açık bir transaction varken asla çağırma.
