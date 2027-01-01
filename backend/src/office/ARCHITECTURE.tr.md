# office: mimari

Sembol sembol ayrıntı: main ve kağıtları için [bölüm 1](../../../guide/tr/backend-office/part-1.md), değişiklik kaydı için [bölüm 2](../../../guide/tr/backend-office/part-2.md). Dizin: [README](../../../guide/tr/backend-office/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

Main hakkında iki şey burada yaşar. Önce: hangi makine olduğu ve birinin bir kopyadan nasıl geri geldiği. Sonra [değişiklik kaydı](#değişiklik-kaydı): üzerinde ne değiştiği ve bir hatayı geri almak. `office` şemasını ve tek bir numarayı paylaşırlar, hiçbirinin çalışması ötekine bağlı değildir.

## Nedir

Bir ağın main'inin hangi makine olduğunu bilen ve bir main'i kopyadan zarar vermeden geri getiren modül. Kelimeler: "main" hesapların ve ödemelerin olduğu sunucu; "node" başka bir sunucu; görevin "numarası" bir main kopyadan her geri geldiğinde artar, hiç gelmediyse 1'dir; "kağıt" (paper) "3 numaradan itibaren main, bu anahtara sahip makinedir" der ve sahibin kök anahtarıyla imzalıdır; "boşluk" (gap) kopya ile eski makinenin sonu arasındaki zamandır.

## Parçalar

Kaynaklar: `backend/src/office/{rules,papers,round,restore}.cpp`, başlıklar `backend/include/ansekai/office/` içinde, parayla ilgili her şey `backend/src/billing/catch_up.cpp` içinde.

- `rules.cpp`: veritabanı, ağ ve saat olmadan her kural. `read_paper`, `newer`, `heard_twice` (aynı diske sahip iki makine), `says_yes`, `may_send`, `may_charge`, `compare_games`.
- `papers.cpp`: bu sunucunun kağıtları, diğer üyelere sorulan soru (`start`, `look_around`, `may_charge`), ona verilen cevap (`POST /api/network/office/state`), emirlerin imzalandığı anahtarlar (`signing_key`, `order_key`), veritabanının yanındaki dosya (`keep_money`, `older_database`).
- `round.cpp`: bir main'in arayı kapatması. Port açılmadan `begin`, dakikada bir `run`, `events`, `charges`, `games`, `server`, `back` parçaları, Network sayfasının route'ları.
- `restore.cpp`: `ansekai --after-restore` ve `ansekai --gap`.
- `deploy/paper.sh`: sahibin bilgisayarında bir kağıt yapar.

Nasıl konuşurlar: `main.cpp`, migration'lardan önce `papers::start` çağırır; `papers::closed()` bir neden söylüyorsa 503'ten başka bir şey vermez. `network/homes.cpp` biletlerinin anahtarını `papers`'a, bir node bir hesabı duymadan önce de `round::may_tell`'e sorar. `billing.cpp` para almadan önce `catch_up::held` ve `papers::may_charge`'a sorar.

## Veri akışları

```
bir main başlar, dakikada bir sorar ya da ücret almak üzeredir
   question(): ağ, ad, numara, bu başlangıç ve öncekiler, kağıdı; tek bir alıcı için imzalı
        -> diğer her üyenin POST /api/network/office/state route'u, HTTPS üzerinden, hepsi aynı anda, en fazla 6 sn
   üye: take_shown() kağıda bakar  -> kök anahtar mı? bu ağ ve main mi? daha yüksek mi?  -> office.papers
        from_main() imzaya bakar   -> heard_twice()
        <- en yüksek numara ve kağıdı, "proven", "twice"; ağın anahtarıyla soran ayrıca kimin çıkarıldığını, kimin içeride olduğunu ve main'in ne zaman duyulduğunu öğrenir
   daha yüksek bir kağıt gelirse  -> step_down(): süreç SIGTERM almış gibi biter, sonraki başlangıcı kapalı kalır
   tek bir evet                   -> may_send(): başlangıçtan önceki e-postalar, Amazon, sürümler, Telegram
   yarıdan fazlası evet derse     -> may_charge()
```

```
ansekai --after-restore     (sunucu durmuş, /etc/ansekai/restoring içinde restore.json, paper.json, paper.json.sig, paper.key var)
   migration'lar, sonra tek bir transaction:
   kağıt ve anahtarı -> office.papers      bu sunucuda kök anahtar yoksa yalnızca numara 2 artar
   o zamandan beri çıkarılan sunucular -> network_removed, gossip'in ve ağın yeni anahtarlarından önce
   renew_numbers(): her sequence + 1.000.000; bekleyen e-postalar bırakılır
   charges_held, arayı kapatan parçalar, status_checked_at
   yalnızca node'da: came_back; signOut ile hiçbir oturum ve ağın hiçbir anahtarı kalmaz, main'in bir kodunu bekler (setup_done = false)
```

```
round::run, her parça bitene kadar dakikada bir
   events    kopyadan dört gün öncesinden itibaren Paddle'ın GET /events'i, en eskisi önce -> billing::take_event, her biri bir kez
             kimsenin bilmediği müşteri -> GET /customers/{id} -> hesap şifresiz geri gelir ya da müşteri artık o e-postaya sahip olan hesabın olur
             bu liste okunana kadar POST /api/billing/paddle 503 verir: Paddle yeniden gelir, henüz kimseye ait olmayan bir şey alınmaz
   charges   GET /transactions?origin=subscription_charge -> catch_up::write_down: buradaki bir ücret ya da satırlarının aylarıyla yeni bir kayıt
   server    yeni anahtarları gönderir, node'da POST /api/network/office/holds: oyunları ve sahipleri, dolu sayfalarla ve bir dakika içinde
             burada olmayan bir engel, daha düşük bir limit ya da verilmiş bir plan -> office.apart, admin seçer
             sonra o node'un account_deliveries'i boşaltılır: her hesabı yeniden duyar
   games     bütün node'lar cevap verince -> compare_games: o zamandan beri yapılan geri gelir, silinen silinir, kopyadan eski olup onda olmayan geri gelmez
   bekleyen ve belirsiz bir şey kalmayınca -> ücretler yeniden alınır
```

## Durum

- PostgreSQL, `office` şeması: `papers`, `here` (tek satır), `told` (kağıdı bilen üyeler), `parts`, `apart`. Hiçbiri başka bir sunucu için değildir. `overage_charges.office`, bir ücretin hangi numara altında gönderildiğidir.
- Bellek: en yüksek kağıt ve kendi kağıdı, onu bilen üyeler, bir node'un duyduğu main başlangıçları (yeniden başlayınca gider), bir üyenin en son ne zaman evet dediği.
- Dosyalar: `/var/lib/ansekai/office.json` (`ANSEKAI_OFFICE_FILE`): parayla ilgili kaç şey olduğu ve `secret.key` ile kilitli anahtarıyla kendi kağıdı. `/etc/ansekai/root.pub` (`ANSEKAI_ROOT_KEY`) her kağıt gelişinde okunur. `/etc/ansekai/restoring`: `--after-restore`'un okuduğu yer. Orada durdukça hiçbir sunucu başlamaz, `network/life.cpp` ilk ona bakar.

## Thread'ler ve kilitler

- `round::run`'ın kendi thread'i vardır. Soru her üyeye kendi thread'inde sorulur ve hepsi beklenir. Bir sunucunun neyi tuttuğunu sormak bir dakika sürebilir, ardından diğerlerine hemen yeniden sorulur: yavaş cevap veren biri main'i başkasının cevabından, böylece bir sürüm vermekten alıkoyamaz.
- `papers.cpp`'deki tek mutex kağıtları korur; başlangıç dışında bir çağrı ya da sorgu sırasında tutulmaz. `may_charge`'ı ödeme thread'i ve panelin istekleri çağırır.
- `after` tek bir transaction'da çalışır ve veritabanına başka biri bağlıyken reddeder.

## Hata ve toparlanma

- Kimse cevap vermezse: site açılır ve çalışır, kodlar ve yeni e-postalar gider. Ücret alınmaz, başlangıçtan önceki e-postalar bekler, sürüm verilmez, Amazon'un kuyruğu okunmaz. On sorudan sonra adminler duyar.
- 1.27.0'dan önceki bir üye 404 verir: bu bir evettir. İki main'i ayırt edemez ve ikisine de uyar, Network sayfası adını yazar.
- `root.pub` olmadığı ya da başkası olduğu için kağıdı almayan üye evet demiş olmaz, sayfa onun da adını yazar.
- Aynı diskin kopyasıyla çalışan iki makine: ikisi de sorar ve her üye birbirini izlemeyen iki başlangıç görür. İkisi de ücret almaz, adminler duyar. Biri kapandıktan üç soru sonra biter.
- Main'in altına elle daha eski bir veritabanı konursa: yanındaki dosya para hakkında daha çok şey bilir; main ücretleri tutar, Paddle'a ve node'lara sorar, aynı numarayla devam eder.
- `--after-restore` kesilir ya da başarısız olursa hiçbir şeyi kalmaz. İyi bir çalışmadan sonra ikincisi bunu söyler ve bir şey yapmaz.
- Bir node, taşındığı makineden eskisine dönerse (`restore-here.sh`, `stay`): `came_back` oradan ayrıldığı andır. Main onun için bir kopyadan sonra yaptığının aynısını yapar.
- Arayı kapatma kesilirse her parça ya bütün olarak yapılmıştır ya da yeniden yapılır; bir kez yazılan ikinci kez yazılmaz (olay, işlem ve oyun kimlikleri).
- Paddle yoksa ya da bir listeyi reddederse parça Paddle'ın sözleriyle bekler, ücretler tutulur.

## Güvenlik sınırları

- Bir main'i yalnızca kök anahtar yapar ve o hiçbir sunucuda değildir. Kağıdı kimin gösterdiği önemli değildir. Biletlerin, gossip'in ya da bir üyenin anahtarı kağıt yapamaz; başka bir ağın, başka bir main'in ya da daha düşük numaranın kağıdı hiçbir şeydir.
- Geri yüklemeden sonra main emirlerini kağıdındaki anahtarla imzalar. Kağıdı bilen bir node başkasını kabul etmez, bir tarayıcının biletini de. Main'in daha eski bir kopyasına sahip olan biri orada emir veremez. Gossip anahtarlarını taşıyan cevap da aynı anahtarın kanıtını taşımak zorundadır.
- Main'in evetine yalnızca kendi kabul ettiği sunucular sayılır ve ağın anahtarlarını yalnızca onlar alır: böyle birinin `network_members` içinde bir sırrı vardır. Gossip'in getirdiği bir adın sırrı yoktur, kopyadan sonra katılmış bir sunucu gibi. Ona kağıt söylenir, sayfada adı yazılır ve adminin bir koduyla yeniden katılır: eski bir kopyaya sahip biri de böyle bir adı imzalayabilirdi.
- Hiçbir üye sözüyle main'i kapatamaz, bunun için kağıt gerekir. Yalan söyleyen bir üye yalnızca kendi evetini esirgeyebilir.
- Bir yabancıya verilen cevapta yalnızca numara ve kağıt vardır, adres başına dakikada 30 soru.
- Bir node'un tuttuğunu söylediği yalnızca kendi oyunları için geçerlidir. İki node'un sahiplendiği ya da burada başkasının olan bir kimlik veya anahtar kimseye verilmez. Bir node'un 1000 oyunu kendiliğinden geri gelir, yazılar kesilir ve temizlenir, geri gelen hesabın şifresi ve planı yoktur.
- `--gap` listesi yanlış ellerdeki bir makineden gelebilir: terminale düz harflerden başka bir şey ulaşmaz ve yalnızca adı verilen satırlardaki hesaplar, oyunlar ve daha düşük limitler alınır, asla bir şifre ya da admin hakkı alınmaz. Listede olmayan hesapların adı yazılır, hiçbiri silinmez.
- Bir node'da root olmuş biri, anahtarlarıyla diğerleri için o node'dur. Adı için yapılan yeni bir kod (`POST /api/admin/network/invite` içinde `again`), node yeniden katılmadan önce main'e onları ve onlarla birlikte ortak anahtarları unutturur.

## Güvenle nasıl değiştirilir

- Yeni bir kural `rules.cpp`'ye, testi `backend/tests/office_test.cpp`'ye girer.
- Para alan her şey bunu yapmadan hemen önce `catch_up::held()` ve `papers::may_charge()`'a sorar. Bekleyen bir şeyi gönderen ya da bir node'a emir veren `may_send()`'e sorar.
- İmzalanan metin (`question_text`, kağıt, `office-word`) sürümler arasında bir biçimdir: değişirse yeni bir ön ek gerekir.
- Arayı kapatan yeni bir parça yeniden çalıştırılabilir olmalı; `office.parts` kontrolünde ve sayfanın kelimelerinde de yer almalıdır.

## Nasıl test edilir

- `backend/tests/office_test.cpp`: her kural ve hangi ödemenin hangi ücret olduğu.
- `backend/tests/e2e/office.py`: her türden yanlış kağıt; ölen ve insanların ödediği, kaydolduğu, engellendiği bir boşlukla geri gelen main; uyanan eski makine; kimseyi ya da ağın yarısını duymayan main; aynı diske sahip iki makine; elle geri konan veritabanı; kök anahtarı olmayan sunucu; Paddle'ın geç ya da main onları beklerken yeniden söylediği olaylar; satın aldıktan sonra yeniden kaydolan biri; kopyadan gelen node, anahtarlarını birinin götürdüğü node, bilerek yavaş cevap veren node ve `E2E_OLDER_NODE` gösterirse yanında daha eski sürümden gerçek bir node.

## Değişiklik kaydı

Bir main; hesaplarındaki, planlarındaki, ödemelerindeki ve ayarlarındaki her değişikliği, öncesinde ne olduğuyla birlikte yedi gün saklar. Yanlış bir `DELETE` ya da `UPDATE`, `ansekai --undo` ile bu kayıttan satır satır geri alınır. Kayıt yalnızca main'de vardır, bir node'da trigger'lar bile yoktur.

### Parçalar

| Dosya | İşi |
| --- | --- |
| `tables.cpp` | Veritabanındaki her tablonun listesi: kimin olduğu, nesinin kayda girdiği, neyin geri gelebileceği. Bir tablonun trigger'ını SQL olarak da bu yazar |
| `keeper.cpp` | Adımlar: trigger'lar kurulur, satırlar numara alır, gölge çıkarılır, tablo karşılaştırılır, eski satırlar gider. Her biri kendi transaction'ıdır |
| `log.cpp` | Adımları çalıştıran thread; kaydı zarar vermeden kapatır ve adminlere söyler. `head()` kaydın nerede olduğunu verir |
| `undo.cpp` | `ansekai --undo` ve `ansekai --forget` |
| `migrations/222_office_log.sql` | Kaydın tabloları, `office` şeması |

Bir paket görevin numarasını taşır, bir kağıt da kendinden önceki son paketi söyler (`log::head`). Kaydın tablolarının adı `log_` ile başlar, yedek hepsinin satırlarını dışarıda bırakır.

### Ana akış

```
listedeki bir tabloda INSERT / UPDATE / DELETE / TRUNCATE
  -> aynı transaction'da office_log_* trigger'ı: yazabilir mi (office.log_word)? -> office.log_fresh'e bir satır
  -> oradaki herhangi bir hata: office.log_lost ilerler, değişikliğin kendisi geçer

her saniye, tek süreç, tek REPEATABLE READ transaction (keeper::number)
  office.log_fresh -> paket numarasıyla office.log_lines, zinciriyle office.log_batches
                   -> office.log_shadow üzerinde oynatılır
her dakika (Log::look_around)
  diskte yer var mı? -> trigger'lar yerinde ve bugünkü sütunlar için mi? -> eski satırlar çıkar -> çok mu büyük? -> kaybolan satır var mı? -> trigger'lar on dakika daha alır
her gece, veritabanının saatiyle üçte
  her tablo gölgesiyle karşılaştırılır, fark düzeltilir ve adminlere söylenir
```

### Ne nerede durur

| Tablo | |
| --- | --- |
| `log_word` | Trigger'ların ne zamana kadar yazabileceği ve kaydın neden kapalı olduğu |
| `log_fresh` | Numarasız satırlar, bir şeyi değiştiren yazar |
| `log_lines` | Paketleriyle satırlar: tablo, `i`, `u` ya da `d`, anahtar, `was`, `now`, transaction (`step`) ve bir özet |
| `log_batches` | Yaklaşık bir saniye için bir satır: office numarası, zaman, bayt ve zincir, yani önceki paketin ve bu paketin satırlarının özeti. `away_since`, ondan önce kaydın açık olmadığını, `lines` doluysa o zamandan beri o kadar satırın yazılamadığını söyler |
| `log_shadow` | Her satır için anahtarının özeti, kaç kez bulunduğu ve sütunlarının toplamı. Değer yoktur, yaklaşık 100 bayt |
| `log_armed` | Bir tablonun trigger'larının hangi sütunlar için kurulduğu, gölgesinin olup olmadığı, ne zaman karşılaştırıldığı ve kaç satırın kaydın dediği gibi olmadığı |
| `log_lost` | Bir sequence, trigger yazamadığında ilerler |

Gece yedeği bunların hiçbirinin satırlarını almaz (`deploy/scripts/backup.sh`). Yedekten gelen bir veritabanında trigger'lar vardır ama izin yoktur; sunucusu yeni bir kayda başlayana kadar hiçbir şey yazılmaz.

### Vazgeçilemeyecek kurallar

- **Satırlar numarayı kaydedildikten sonra alır.** Daha küçük id'li bir transaction daha geç kaydedilebilir; "gördüğüm son numaradan sonrası" diye soran onu kaybeder. Bu yüzden orada olanı tek bir süreç alır (`pg_try_advisory_xact_lock(7262342)`), aynı veritabanındaki iki sunucu bunu birlikte yapmaz.
- **Numara ve tablo aynı andan.** Gölge, önce gördüğü bütün satırlara numara veren transaction'da çıkarılır ve karşılaştırılır. Sonradan kaydedilen şey sonraki satırlardadır ve henüz hiçbir gölgede yoktur.
- **Kayıttan önceki kimse kalmaz.** Gölge çıkarılmadan önce tablo bir an kilitlenir (en çok 20 ms): ona satır bırakmadan yazan herkes o zaman işini bitirmiştir.
- **Toplamın sırası yoktur.** Gölge, sütun özetlerinin XOR'udur. Bir değişiklik eski değeri çıkarır, yenisini koyar; giden bir satır geride hiçbir şey bırakmamalıdır. Bırakırsa kayıtta bir şey eksiktir: tablo yeniden okunur ve adminler bunu duyar.
- **Aynı satır, aynı metin.** Trigger zamanları, bağlantının ayarı ne olursa olsun UTC yazar.
- **Tablonun sütunları değişirse:** `run_migrations` her dosyadan sonra, onun transaction'ında `follow_migration()` çağırır ve trigger'lar yeniden kurulur. Elle yapılan değişikliği bir sonraki bakış yakalar. Gölge de yeniden çıkarılır.

### Nasıl yolda durmaz

- Bir oyuncunun kaydı `users.storage_bytes` değerini değiştirir. `users` trigger'ı baktığı sütunları adıyla söyler (`UPDATE OF`), bu yüzden çağrılmaz bile. `games`, `jams`, `network_members` ve `site_settings` de böyledir; diğer tablolarda her ifade için bir trigger vardır.
- Trigger, birinin tuttuğu bir kayıt tablosunu en çok 200 ms bekler.
- Sunucu süresini son uzattıktan sonra en çok on dakika yazar. Geri dönen eski bir sürüm ya da kapalı bir sunucu bu süreyi doldurur, hiçbir şey birikmez.
- Şu durumlarda kapanır: diskte `ANSEKAI_LOG_SPARE_MEGABYTES` değerinden az yer kaldıysa, kayıt `ANSEKAI_LOG_MEGABYTES` değerinden fazla tutuyorsa ya da art arda üç bakışta satır kaybolduysa. Yer azsa tabloları `TRUNCATE` ile boşaltır, disk yerini hemen geri alır. Bir saat sonra yeniden dener, sonra iki, sonra dört, en çok 32 saat sonra.
- Kaybolan bir satır zamanıyla `log_batches` içinde durur, hemen ardından her tablo karşılaştırılır ve hiçbiri farklı değilse adminler satırın kendisini duyar: `overage_use`, `billing_servers` ve `billing_spans` tablolarının gölgesi yoktur.
- Satırlar bu boyutun en çok yarısını tutar. Daha fazlaysa önce 1000'den fazla satırı olan kayıtlarınki, sonra en eskiler gider: bütün gün tek bir satırı değiştiren yalnızca o satırın geçmişini kaybeder.
- Bedava bir diskte ölçüldü: bir kayıt olma 0,15 ms, bir hesap değişikliği 0,1 ila 0,2 ms uzar, bir oyuncunun kaydı hiç uzamaz. 20.000 hesabı tek `UPDATE` ile değiştirmek 0,35 s yerine 1,5 s sürer.

### İçinde asla olmayanlar

- Birini içeri alan ya da birinin geri aldığı şeyleri tutan tablolar: oturumlar, kodlar, biletler, kurtarma kodları, programların token ve izinleri, deploy key'ler. Yoldaki mailler.
- Şifre özeti gibi `marked` sütunların değerleri. Satırda yalnızca özetleri durur. Giden bir satırınkiler, dönüşü için `kept` içinde tutulur.
- Resimler ve bir oyunun içindeki her şey.

### Geri alma

`undo()` bir tablonun iki an arasındaki satırlarını okur ve ne yapacağını gösterir. Satırlar, onları sütun sütun değiştiren transaction'lara göre bir araya gelir (`Change::way`) ve her grubun ilk 50'si ekrandadır: bir hata, çok satırlı tek bir transaction'dır; o dakikada birinin aldığı plan ise kendi başına bir gruptur, bu yüzden görülmeden geri alınmaz. O arada kayıt kapalıysa, şu an kapalıysa ya da satır kaybettiyse söyler. Evet denince her satır kendi transaction'ında işlenir: binlercesini kimse beklemez ve yarıda kesilen bir geri alma yeniden çalıştırılınca kalanıyla devam eder.

- Giden bir satır, o zamandan beri başına başka bir şey gelmediyse, gittiği andaki haliyle döner. Hesap, admin işareti olmadan ve daha yüksek bir `access_epoch` ile döner.
- Bir sütun, hâlâ o aradaki son satırın bıraktığı değerdeyse geri döner. `UPDATE` bunu bir kez daha sorar; bakışla evet arasındaki değişiklik kazanır. Bir plan, o aradaki `plan_history` satırlarını da götürür; kullanım ayının en iyi planına göre sayılır.
- Asla dönmeyenler: tek başına giden hesap (`--key` ile adı verilmedikçe), `deleted_at` değeri olan oyun, ödenmemiş bir tahsilat, hâlâ dağıtılan bir hediye, `fixed` ve `marked` içindeki sütunlar.
- `Back::Money` tabloları kendi adlarını ister ve yalnızca satırları geri getirir.
- Okuduğu paketler önce zincirleriyle karşılaştırılır.
- Veritabanından gelen metin `shown()` içinden geçer: root'un terminaline hiçbir kontrol karakteri ulaşmaz.

`forget()` bir hesabın satırlarını, ona bağlı her şeyinkini ve e-posta adresini taşıyanları siler.

### Nasıl değiştirilir

- **Yeni tablo:** `tables.cpp` içine bir satır, yoksa `office_log_test` kalır. Kimin olduğunu, main'insa neyin girdiğini ve neyin geri gelebileceğini yaz.
- **Yeni sütun** kendiliğinden girer. Sır tutan bir sütun `marked` ya da `apart` içine yazılır; test `token` ya da `hash` gibi adlara bakar.
- **Bir migration'ın yapması gereken bir şey yoktur.** PostgreSQL, bir trigger'ın adını söylediği sütunu silmeyi ya da türünü değiştirmeyi reddeder. `run_migrations` böyle bir dosyayı, önünde `step_aside()` ile bir kez daha çalıştırır ve trigger'lar arkasından yeniden kurulur. Bunu `psql` içinde elle yapan, önce o tablodaki `office_log_update` trigger'ını siler; bir sonraki bakış onu yeniden kurar.
- **Trigger'da başka SQL:** `trigger_sql()` değişir. Tablonun işareti de değişir ve her sunucu trigger'ları bir sonraki bakışta yeniden kurar.

### Testler

- `tests/office_log_test.cpp`, kendi veritabanında: liste, her adım, yukarıdaki her kaza ve sekiz yazar, kesilen bağlantılar ve durmalarla rastgele bir bölüm. Sonunda yalnızca satırlar tabloları vermeli ve her gölge oturmalıdır. `E2E_LOG_SECONDS` süreyi uzatır.
- `tests/e2e/office_log.py`: çalışan main'de geri alma ve unutma, geri gelmemesi gerekenler, öldürülen sunucu, geri dönen eski sürüm (`E2E_OLDER_NODE`), yer kalmaması, yedek, node. Testlerin bütün koşusu main'in kaydına yazılır ve beş saniyede bir karşılaştırılır, sonunda `test_log_of_the_run` bakar.
