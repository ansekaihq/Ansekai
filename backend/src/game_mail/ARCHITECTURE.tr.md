# game_mail modülünün mimarisi

Bir oyun oyuncularına yazar: unutulan bir parola ya da yeni bir adres için kodlar ve sunucu kodunun gönderdiği mailler. Bunun için ya geliştiricisinin bağladığı mail hesaplarını ya da Amazon SES üzerinden giden bir Ansekai adresini kullanır. Yeni başlayanlar için rehber [guide/tr/backend-game-mail/README.md](../../../guide/tr/backend-game-mail/README.md) dosyasındadır; her fonksiyon [bölüm 1](../../../guide/tr/backend-game-mail/part-1.md) (veritabanı gerektirmeyenler), [bölüm 2](../../../guide/tr/backend-game-mail/part-2.md) (hesaplar, şablonlar, kuyruk, route'lar) ve [bölüm 3](../../../guide/tr/backend-game-mail/part-3.md) (Ansekai adresleri) içinde anlatılır. İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Kelimeler: **hesap**, geliştiricinin sunucusu ve girişiyle birlikte bir mail adresidir, **bağlı hesap** (`own`) da denir. **Ansekai adresi** (`ready`), bizim alan adımızın altındaki, sunucusu ve girişi olmayan bir addır, `moonfall@ansekai.games` gibi. **Sahip**, panele giriş yapmış geliştiricidir. **Oyuncu**, oyunun kullanıcısıdır. **Şablon**, panelde parçalardan kurulan bir maildir; tek tasarımı ve bir ya da daha çok dilde metinleri vardır. **Kod**, bir posta kutusunu kanıtlayan sekiz harftir. **Home**, oyunun yaşadığı sunucudur, **main** panelin durduğu sunucudur. Sitenin kendi mailleri (giriş kodları, bildirimler) başka bir modülündür: [mail](../mail/ARCHITECTURE.tr.md). İkisi hiçbir kuyruğu, hesabı ya da thread'i paylaşmaz.

## 1. Parçalar

| Parça | Dosyalar | İş |
|---|---|---|
| Biçimler | `forms.hpp`, `forms.cpp` | Adresler, host'lar, satırlar, metinler, adlar ve başlıklar için tek bir katı biçim |
| Koruma | `guard.hpp`, `guard.cpp` | Bir soketin hangi adrese açılabileceği ve `ANSEKAI_MAIL_TEST` test sunucusu |
| Bağlantı | `smtp.hpp`, `smtp.cpp` | libcurl üzerinden tek bir mail sunucusuyla konuşma; `Watch` süresi dolan soketleri bitirir |
| Mektup | `letter.hpp`, `letter.cpp` | Bir mailin baytlarını yazar, kod ve deneme maillerinin sözleri buradadır |
| Şablon | `template.hpp`, `template.cpp` | Bir şablonu ve kodlu bir mailin tasarımını okur ve kontrol eder, bir mailin dilini seçer |
| Sayfa | `page.cpp` | Bir mailin HTML'ini ve metnini, altındaki satırlarla yazar, yazı tiplerini bilir |
| Doldurma | `filling.hpp`, `filling.cpp` | Değerleri metinlere, adreslere ve QR kodlara koyar, renkleri karşılaştırır |
| Resim | `picture.cpp` | PNG temizler |
| Noktalar | `pixels.hpp`, `pixels.cpp` | Bir PNG'nin noktalarını zlib ile okur ve yazar, bir resmi keser ve küçültür |
| QR kod | `qr.hpp`, `qr.cpp`, `qr_picture.cpp` | Bir metni QR koda çevirir ve ortasında bir logoyla çizer |
| Çizim | `drawing.cpp` | Tek bir mailin taşıdığı resimleri yapar, sonraki mailin yeniden isteyeceğini saklar |
| Şablonlar | `templates.hpp`, `templates.cpp` | Şablonlar, sürümler, resimler ve kodlu maillerin tasarımları, veritabanında |
| Hesaplar | `accounts.hpp`, `accounts.cpp` | Bir oyunun mail hesapları ve kilitli parolaları |
| Sipariş | `order.hpp`, `order.cpp` | Sunucu kodunun `ansekai.mail.send` çağrısı: bütün kontroller, sonra kuyrukta bir satır |
| Tercihler | `choices.hpp`, `choices.cpp` | Her mailin altındaki, oyuncunun mailleri kapattığı sayfa |
| Küçük sayfa | `small_page.hpp`, `small_page.cpp` | Maillerdeki linklerin arkasındaki sayfaların görünümü ve başlıkları |
| Gönderici | `sender.hpp`, `sender.cpp` | Kuyruktan mail alan ve sonuçlarını yazan thread |
| Route'lar | `routes.hpp`, `routes.cpp` | Oyunun paneldeki Mail sayfası, ayarlarındaki Mail sekmesi ve sahibe giden bildirim |
| Ready | `ready.hpp`, `ready.cpp` | Bir oyunun home'unun bir Ansekai adresi hakkında bildikleri: izin verilen adlar, bir günün mailleri, hangi hesabın gönderdiği ve bir mailin main'e giden yolu |
| Post | `post.hpp`, `post.cpp` | Bu adreslerin main'deki tarafı: adlar, sınırlar, her maile verilen cevap, geri dönenler ve mailleri durduran şeyler |
| Post route'ları | `post_routes.cpp` | Geliştiriciler, admin ve diğer sunucular için route'ları |
| Tester'lar | `testers.hpp`, `testers.cpp` | Bir geliştiricinin deneme gönderdiği insanlar, davetleri ve onun sayfası |
| Amazon | `ses.hpp`, `ses.cpp` | Amazon SES'e ve kuyruğuna yapılan çağrılar ve cevapların anlamı |

Başlıklar `backend/include/ansekai/game_mail/`, kaynaklar `backend/src/game_mail/` klasöründedir.

```
panel (sahip) --HTTP--> routes.cpp --> accounts.cpp, templates.cpp -----+
oyun istemcisi --> players/routes.cpp --> players/codes.cpp --add_code--+--> PostgreSQL
sunucu kodu --> plugins/vm.cpp (ansekai.mail.send) --> order.cpp -------+      game_mails
                                                                                 |
                         sender.cpp: veritabanıyla tek thread  <-----------------+
                              |  işler                ^  sonuçlar
                              v                       |
                         48 hızlı, 16 yavaş, 8 deneme thread'i (smtp.cpp, veritabanı yok)
                              |
                              v
                         geliştiricinin mail sunucusu

oyuncu --> mailin altındaki link --> choices.cpp --> mail_refusals
```

Bir Ansekai adresinin maili aynı kuyruktan başka bir yolla çıkar:

```
oyunun home'u                             main                                    Amazon
sender.cpp --> ready.cpp hand_over -----> post.cpp send --> ses.cpp ------------> SES
  main'de 6 thread,                         ^  |                                   |
  bir node'da 2                             |  v                                   v
  main'de bir fonksiyon çağrısı,            |  ready_names, ready_mails,         topic ve kuyruk
  bir node'dan /api/network/mail/send       |  ready_blocked, mail_testers         |
                                            +-- run, listen <----------------------+
```

Modülün dışında: `players/codes.cpp` biletleri ve kodları yapar, `code_account`, `add_code` ve `wake` çağırır. `plugins/vm.cpp` `ansekai.mail.send` çağrısını sunar. `rooms/network.cpp` başka sunucudaki bir oda için çağrıyı çalıştırır. `network/homes.cpp`, başka sunucudaki bir oyun için `tell_owner` çağırır. `forget_logins` silinen bir oyun için çağrılır, `games/routes.cpp` içinde ve node'da `network/homes.cpp` içinde; satırları daha sonra `games/games.cpp` siler. `site/secrets.cpp` parolaları kilitler ve anahtarları yapar. `main.cpp` route'ları ekler ve göndericiyi çalıştırır. Ansekai adresleri için `post::run`'ı da çalıştırır, `network/homes.cpp` main'in bir geliştirici hakkındaki kararlarını node'lara söyler, `billing/billing.cpp` yeni bir plandan sonra `try_again` çağırır, `games/routes.cpp` silinen bir oyun için `release_name` çağırır, `site/aws.cpp` Amazon'a giden çağrıları imzalar, `usage/` gönderilen mailleri sayar.

## 2. Ana veri akışları

### 2.1 Bir hesap

```
POST /api/game/mail/save
  caller_of: giriş yapmış sahibin kendisi, deploy anahtarı ve program değil  (401 / 404)
  bir saatte 60 değişiklik
  save_account
    biçimler: adres, ad, host, port 465 / 587 / 2525, giriş, günlük mail sayısı
    anahtar dosyası var, adres ağdaki bir adın altında değil
    oyunun sırası (db::line_up) -> adres boşta, planda yer var
    başka host, port ya da kullanıcı adı parolayı yeniden ister
    parola id, host, port ve adla birlikte kilitlenir
  tell_owner: sahibe sitenin bir maili
  200 + bütün hesaplar, parola asla yok
```

Yeni bir hesabın ve sunucusu, girişi ya da adresi değişen bir hesabın `tested_at` değeri yoktur. Bir deneme ulaşana kadar yalnız deneme gönderir.

Bir Ansekai adresi `POST /api/game/mail/ready` ile kaydedilir: bir ad, mailin kimden geldiği ve cevapların nereye gittiği. Home adı main'e sorar (`take_name`) ve bağlı hesapların yanına `ready` türünde bir satır yazar. Planda yer tutmaz ve deneme istemez.

Bir oyunun ilk hesabı ana hesabıdır. Solo'da alınmış bir Ansekai adresi ana hesap değildir, plan daha fazlasını verince onun işini yapar (`sending_account`). O sırada bağlı bir hesap eklenirse `save_account` önce Ansekai adresini ana hesap yapar: yeni hesap henüz denenmemiştir ve denenene kadar kodlar dururdu.

### 2.2 Bir oyuncunun kodu

```
POST /api/players/forgot, verify ya da email   (players/routes.cpp)
  codes::ask: code_account (ana hesap, denenmiş, planın içinde, 10 dakikadan, bir Ansekai adresiyse 9 dakikadan uzun dinlenmiyor), yoksa 503 mail_off
              kapalı olan, adı olmayan, yalnız deneme gönderen ya da bir dakikadan uzun dinlenen bir ana Ansekai adresi işi gönderebilen bağlı bir hesaba verir
  tek transaction: player_codes'ta satır + add_code: game_mails'te satır, öncelik 0
  wake
gönderici: bileti yeniden okur, kodu onun hash'inden yapar, maili oyunun tasarımında yazar
```

Kod hiçbir tabloda ve hiçbir log'da yoktur. Biletin hash'inden bu sunucunun bir anahtarıyla üretilir: bir kez mail yazılırken, bir kez de oyuncu onu yazdığında. Mailin sözleri bu sunucunundur (`code_words`); tasarım her birini rolüyle anar ve nasıl göründüğünü söyler (`code_look`).

### 2.3 Sunucu kodunun bir maili

```
ansekai.mail.send(player, { from, template, language, params, key })
  order.cpp place(), çalışmanın transaction'ı içinde
    key, gönderen, hesap denenmiş ve planın içinde, şablon, dil, değerler, boyut
    oyuncu: var, e-postası var, kanıtlanmış, istemiyorum dememiş
            bir Ansekai adresi için kanıt bizim bir mailimizle ya da Google'dan geldi (players.email_sure_at)
    aynı key gitmiş -> true, already_sent
    bir oyuncuya günde on, bir müşterinin bekleyen 1000 ya da 10000 maili
    bir Ansekai adresinden: durdurulmamış, plan denemeden fazlasını gönderiyor, ayın kullanımı sınırının altında
    game_mails'e INSERT, şablonun sürümü, dil ve değerlerle
  çalışma commit eder -> mail bekler;  hata verdi ya da denemeydi -> hiçbir şey yok
```

Bir ret, kod için `false` ve bir kelime, oyunun logları için bir satırdır. İkisinde de oyuncunun adresi yoktur.

Dil, istenen dildir ya da ona yakın olandır: `tr-TR` için `tr`, `pt` için `pt-BR` (`pick_language`). Şablonda ikisi de yoksa mail ilk dilde gider ya da çağrı `no_language` verir ve loglara bir uyarı yazılır. Bunu geliştirici her şablon için seçer, uyarıyı da kapatabilir.

### 2.4 Gönderici

```
run(), her saniye ya da biri wake() çağırınca:
  write_down      thread'lerin sonuçlarını satırlara yazar
  give_back       veritabanı giderken alınmış mailler
  look_for_mails  önce denemeler, sonra bekleyen maili olan hesaplar, en uzun süredir sıra gelmeyen önce
     take         günün ve dakikanın sayıları, parola açılır, satırlar UPDATE ... FOR UPDATE SKIP LOCKED
                  oyuncuyla ilgili her şey şimdi okunur, mail yazılır
     submit       hızlı, yavaş ya da deneme thread'lerine bir iş
  look_for_ready  Ansekai adresleri: her birinden bir mail, onu main'e veren bir thread'e; kapalıyken yalnız kodlar
```

### 2.5 Editörden maile bir şablon

```
POST /api/game/mail/template/save              POST /api/game/mail/codes/save
  read_template: her alan, metin ve görünüm      read_code_design: her söz bir kez ve okunur
  save_template: resimler, ad, yer               save_code_look: resimler, sözler yakın durur
        |                                              |
        v                                              v
  mail_template_versions, yeni bir sürüm         mail_code_designs, her tür için bir satır
        |                                              |
        +-- drawn (drawing.cpp): ikisinin resimleri ---+
        |                                              |
        v                                              v
  write_template (page.cpp)                      write_code (page.cpp)
```

Önizleme, bir deneme ve mailin kendisi aynı üç fonksiyondan çıkar.

Resimler bir maile üç yoldan girer:

- **Mailin içinde.** Bir PNG olarak gider ve HTML onu `cid:` ile anar. Parçanın bir yüksekliği varsa sunucu resmin ortasını o şekle keser. Önizleme onu bütün alır, bir tarayıcı kendisi keser.
- **Bir adresten.** Parçanın `url`'i, host'un arkasında parametrelerle, ya da adresin tamamı olan, `picture` türünde tek bir parametre. Oyuncu maili açınca onu mail uygulaması yükler, parçanın bir yüksekliği varsa keser.
- **Bir QR kod.** Sunucu onu şekilleri, renkleri ve bir logoyla PNG olarak çizer. Bir link ya da bir kod taşır. İçinde bir parametre olan, her oyuncu için çizilir.

Bütün oyuncuların mailinde aynı olan şey, yani kesilmiş bir resim, küçültülmüş bir logo ya da parametresiz bir QR kod, bir kez yapılır ve bellekte tutulur.

Veritabanındaki bir şablon her okunduğunda yeniden kontrol edilir. Orada iki biçim durur: dilleri olan satırlar ve 1.21.0'ın kaydettiği, tek dilli parça listesi. `read_template` ikisini de alır.

### 2.6 Tercih sayfası

```
GET  /api/mail/choices?t=...   iki tercihi gösterir, hiçbir şeyi değiştirmez
POST /api/mail/choices?t=...   what = template | address, wish = stop | allow
                               ya da bir mail uygulamasının List-Unsubscribe=One-Click'i: adresi kapat
  t bu sunucunun bir anahtarıyla açılır -> mail_links'teki satırın anahtarı -> bugün o posta kutusu olan oyuncu
```

### 2.7 Bir Ansekai adresinden mail

Amazon'la yalnız main konuşur. Anahtar ondadır ve bütün oyunların birlikte ne gönderdiğini yalnız o bilir. Home maili yazar ve parçaları halinde verir. Gerisine main karar verir: hangi adresten çıktığına, kimin olduğuna ve gidip gitmeyeceğine. Sunucu kodunun gönderdiği maile burada text maili denir.

```
take_ready (home)      game_mails'in tek satırı, parçaları halinde mail, çizilmiş resimleri
hand_over (home)       main'in kendisinde post::send, bir node'dan POST /api/network/mail/send
post::send (main)
  biçimi, kapıda bir yer, admin'in anahtarı
  oyun çağıran sunucuda yaşıyor ve bir adı var, hiçbir şeyi durdurulmamış
  text maili kanıtlanmış bir adrese, deneme geliştiriciye ya da bir tester'a gider
  take, geliştiricinin sırasında tek transaction:
    token: eski bir mail eski cevabını verir
    posta kutusu engelli değil
    geliştiricinin günü, frenler, Amazon'daki günümüz, bu saniyedeki yer
    ready_mails'te satır: "sending"
  ses::send
  judged: cevabın bu mail ve diğerleri için anlamı
settle_ready (home)    cevap game_mails'e, gönderilen bir mail fatura için sayılır
```

Dört cevap vardır. `sent` ve `refused` maili bitirir. `later` onu deneme hakkıyla geri koyar, kaç saniye süreceğini ve yalnız bu mailin mi, adresin text maillerinin mi yoksa bütün maillerinin mi bekleyeceğini söyler. `unsure`, mailin tamamının Amazon'da olduğunu ve Amazon'un evet demediğini anlatır. Bir text maili ya da bir deneme o zaman biter, bir kod 20 saniye sonra bir kez daha gider (`kOnceMore`): biri onu bekler ve aynı kodun iki kez gelmesi zarar vermez.

Hiçbir şey duymayan bir home aynı token'la yeniden sorar, main de bildiğini söyler. O mailin sonunu bilmiyorsa bir kod bir kez daha gider, başka her şey `unsure` olur. Main bir denemeyi yalnız sonu bilinmiyorsa sayar (`tries`), ertelenen bir mail hiçbir şey kaybetmez.

Cevabı `off` ya da `no_address` olan bir kod, gönderebilen biri varsa oyunun bağlı bir hesabına geçer ve o adres için sırada bekleyen diğer kodları da yanında götürür (`settle_ready`). O zaman adresleri yalnız geliştiriciye kanıtlarlar, bu yüzden `player_codes.ours` false olur.

### 2.8 Bir günün basamakları

Bir gün son 24 saattir ve bir geliştiricinin bütün oyunları için sayılır: Solo'da 0, Studio'da 1.000, Live'da 10.000, ya da admin'in onayladığı bir sayı. 0 yalnız deneme gönderir. Son kısım, şu an bir kod bekleyenler için ayrılır.

| Kullanılan | Geliştiricinin gününden | Amazon'daki günümüzden |
|---|---|---|
| %50 | | Bu günde 1.000 ya da daha çok mail göndermiş geliştiricilerin text mailleri durur |
| %75 | Text mailleri durur | |
| %80 | | Bütün text mailleri ve denemeler durur |
| %90 | Kanıtlanmamış adreslere kodlar durur | Kanıtlanmamış adreslere kodlar durur |
| %98 | | Her şey durur |
| %100 | Kodlar durur | |

Denemeler güne sayılmaz: bir geliştiricinin 100, bir tester'ın beş denemesi vardır. Yalnız geliştiriciye ve tester'lara giderler. Tester, bir davet almış ve onun sayfasındaki düğmeye basmış biridir (`testers.cpp`).

### 2.9 Kontrol ve frenler

```
post::run (main), her saniye:
  read_switch     açık mı, son iyi kontrol bu ayarlara mı ait
  ask_one         Amazon'a tek soru: 5 dakikada bir ya da bir ret isteyince (look_now) hesabımız, değilse bir tenant ya da bir kontrol
  30 sn'de bir    settle_check, count_bounces
  24 saatte bir   bir kontrol: her zaman geri dönen bir mail ve her zaman spam denen bir mail; iyi biri yoksa saatte bir
  uyarılar        26 saattir iyi bir kontrol yok, bir saattir susan bir kuyruk
listen, kendi thread'inde:
  Amazon'un kuyruğu --> hear: bounced_at, complained_at, ready_blocked
```

Admin anahtarı ancak iki maili de geri gelmiş bir kontrolden sonra açabilir. İyi bir kontrol olmadan 26 saat geçerse text mailleri ve denemeler bekler, kodlar devam eder: bounce'ları o zaman kimse duymaz.

| Fren | Ne zaman | Ne bekler |
|---|---|---|
| Bir geliştiricinin | Kanıtlanmamış adreslere giden 10 kod ve bunların onda biri bir günde geri döndü | Bu geliştiricinin bu kodları |
| Bir geliştiricinin | Bir haftada 3 kişi ve binde biri text maillerine spam dedi, ya da 10 posta kutusu ve yirmide biri geri döndü | Text mailleri, admin bırakana kadar |
| Bir geliştiricinin | Tenant'ı Amazon ya da admin durdurdu | Bütün mailleri |
| Herkesin | Bir günde 20 posta kutusu ve yüzde 3'ü bir maili geri gönderdi, her geliştiriciden en çok 9'u ve denemeler hariç | Kanıtlanmamış adreslere kodlar |
| Herkesin | Aynısı, yüzde 5 ile | Text mailleri ve denemeler de |

Bir geliştirici 9'dan fazla sayılmaz, çünkü 10'da onun kendi freni tutar. Böylece tek bir oyuna uydurma adresler yazan biri diğerlerini asla durduramaz.

Her geliştirici Amazon'da kendi tenant'ıdır. Böylece Amazon birini durdurabilir ve diğerleri devam eder. Kanıtlanmamış adreslere kodlar bir tenant daha üzerinden gider, `strangers`: bir oyuna yanlış adresler yazan biri geliştiricisine zarar vermez. Bir kontrolün maillerinin tenant'ı `checks`'tir.

## 3. Durum ve nerede yaşadığı

| Durum | Nerede | Ömrü |
|---|---|---|
| Hesaplar ve Ansekai adresleri | `game_mail_accounts` (`kind`, `own` ya da `ready`) | Sahip kaldırana kadar. Silinen bir oyun parolaları hemen kaybeder |
| Kuyruk ve geçmiş | `game_mails` | Biten bir mail 7 gün, key'i olan 30 gün. Adresi, değerleri ve bileti mail bitince gider |
| Şablonlar | `mail_templates`, `mail_template_versions`, `mail_template_names` | Kaydederken beş sürüm, bir saat sonra yalnız en yenisi ve bir mailin beklediği sürümler. Bir şablonun 20 adı |
| Resimler | `mail_images` | Bir şablon ya da kodların bir tasarımı onları gösterdiği sürece, ilk günlerinde her durumda |
| Kodlu maillerin tasarımları | `mail_code_designs` | Bir oyunun her türü için bir satır: `reset`, `verify`, `change`. Satırı olmayan bir tür, 1.21.0'ın tuttuğu `mail_looks`'taki rengi ve logoyu alır |
| Oyuncuların istemediği şeyler | `mail_refusals` | Oyuncuyla birlikte |
| Linkler | `mail_links` | Onu taşıyan son mailden iki yıl sonrasına kadar ya da oyuncuyla birlikte |
| Kodların biletleri | `player_codes` (players modülü) | Bir gün, bir günün mailleri buradan sayılır |
| Dakikalar, reddedilen girişler, gönderecek bir şeyi olmayan hesaplar | bellek (`Sender`) | Sunucu durana kadar |
| Test sunucusu, sitenin adresi | bellek, `configure` ayarlar | Sunucu durana kadar |
| Fatura için Ansekai adreslerinin mailleri | `mail_usage`, `usage_days.mails` | Oyunla birlikte |
| Bir geliştiricinin ne gönderebileceği, neyin durdurulduğu | `users.mail_day_limit`, `mail_day_plan`, `mail_stopped` | Main'de, home'larda bir kopyası. `mail_stopped_why`, `mail_stopped_at`, `mail_lifted_at` ve `mail_tenant_at` yalnız main'de |
| Adlar | main'de `ready_names` | Oyunla birlikte. Ondan sonra 90 gün, o addan kimse mail almadıysa hiç. Admin'in kapattığı bir ad kalır |
| Amazon'a verilen mailler | main'de `ready_mails` | 30 gün, adresin yerine bir anahtarla ve metni olmadan |
| Hiçbir şey almayan posta kutuları | main'de `ready_blocked` | Olmayan bir kutu herkes için 14 gün. Bir maili başka bir nedenle geri gönderen kutu, o geliştiricinin text mailleri ve denemeleri için 3 gün. Bir complaint ve "bir daha asla" süresiz. Admin bir posta kutusunu yeniden açabilir, ama davetlere denen "bir daha asla" kalır |
| Bir adresin kanıtını kimin taşıdığı | `players.email_sure_at`, `player_codes.ours` (players modülü) | Oyuncuyla ve biletle birlikte |
| Tester'lar | main'de `mail_testers` | Onlar ya da geliştirici bitirene kadar, cevapsız bir davet 8 gün |
| Daha çok mail istekleri | main'de `mail_limit_requests` | Her geliştirici için bir tane, sonuncusu |
| Anahtar ve kontrolü | main'de `site_settings.ready_mail` ve yanındaki dört sütun | Her zaman |
| Amazon'daki hesabımız, frenler, bu saniyedeki yer | main'in belleği (`post.cpp` içindeki `Desk`) | Sunucu durana kadar, sonra yeniden bakar |
| Kesilmiş resimler, küçültülmüş logolar, herkes için aynı olan QR kodlar | bellek (`drawing.cpp` içindeki `Kept`) | Birlikte 16 MB, en uzun süredir kullanılmayan önce gider. Sunucu durana kadar |

Migration'lar: `188_game_mail.sql`, `189_player_codes.sql`, `190_mail_templates.sql`, `191_mail_refusals.sql`, `192_mail_template_images.sql`, `193_mail_queue.sql`, `194_mail_accounts_apart.sql`, `197_mail_languages.sql`, `206_ready_mail.sql`. Bütün satırlar oyunun home'undadır, yukarıda main'de durduğu yazılanlar dışında.

`game_mails` içindeki bir satırın dört durumundan biri vardır: `waiting`, `sent`, `unsure` (sunucu metnin tamamını aldı ve hiç cevap vermedi) ve `failed`. `stage` nereye kadar geldiğini söyler: konuşmadan `connect`, `secure`, `certificate`, `blocked`, `login`, `no_login`, `sender`, `recipient`, `data`, `text`, `day_is_full`, `unsure`, `sent`; bu sunucudan `sending`, `account`, `password`, `template`, `no_address`, `opted_out`, `late`, `written`. Bir Ansekai adresinin mailinde orada main'in kelimesi durur, `tester_full`, `no_tester` ya da `bounced` gibi, hepsi rehberin [bölüm 3](../../../guide/tr/backend-game-mail/part-3.md#dört-cevap)'ündedir. `code` sunucunun üç rakamını tutar, cevabından başka bir şey tutmaz.

## 4. Thread'ler ve kilitler

- Veritabanıyla her şeyi tek bir thread yapar (`game_mail::run`, `main.cpp` başlatır). Gönderen thread'ler ona hiç dokunmaz; bu yüzden yavaş bir mail sunucusu hiçbir veritabanı bağlantısını tutmaz ve bir mail gönderilirken açık bir transaction olmaz.
- Çabuk cevap veren hesaplar için 48, yeni hesaplar ve 5 saniye ya da daha uzun sürenler için 16, denemeler için 8 thread vardır. Yavaş bir sunucu yalnız başka yavaşlarla karşılaşır.
- `Sender::done_mutex` biten işlerin listesini korur. Genel `mutex` test sunucusunu ve `wake` bayrağını korur. `Watch`'ın 256 yeri için kendi mutex'i vardır.
- QR kodlar, maili gönderen thread'de ya da önizleme isteğinin thread'inde çizilir, resimler orada kesilir. Bütün oyunların maillerini alan tek thread yalnız yapılacakları şeyleri verir. `drawing.cpp` içindeki `Kept`'in listesini bir mutex korur, bir resim yapılırken serbesttir.
- Bir saat thread'i her saniye `Watch::look` çağırır. Bir temizlik thread'i dakikada bir kendi bağlantısıyla `clean` çalıştırır.
- Göndericinin transaction'ları bir satır için en çok 1 saniye, bir ifade için 5 saniye bekler (`kPatience`). `settle` önce hesabın satırını `NOWAIT` ile alır: hesabını birinin tuttuğu bir iş sonraki turda yazılır, diğerleri onu beklemez.
- Bir oyunun hesap ve şablon değişiklikleri tek sırada durur (`game mail <oyun>` ile `db::line_up`), böylece sayılar ve ana hesap doğrudur.
- `place` oyuncunun satırını asla kilitlemez. Hesabın satırını `FOR KEY SHARE` ile tutar; o anda çıkarılan bir adresin ya maili vardır ya da onu reddeder.
- Bir mail `FOR UPDATE SKIP LOCKED` ile alınır ve 15 dakika sonra yeniden serbesttir (`kLeaseMinutes`), bir Ansekai adresinin maili bir dakika sonra.
- `post::send` içindeki bir mail `Desk::inside`'da sayılır. Duran bir main yenisini içeri almaz ve içeridekiler yazılana kadar bekler.
- Ansekai adreslerinin maillerinin main'de 6, bir node'da 2 kendi thread'i vardır. Text mailleri ve denemeler bunların 4'ünü ve 1'ini alır, diğerleri kodlar içindir. Main'de diğer sunucuların aynı anda en çok 3 çağrısı içeridedir, onların thread'leri odaların çağrılarını da taşır.
- `post::run` main'de tek bir thread'dir. Amazon'a hesapları, tenant'ları ve alan adını yalnız o sorar, saniyede bir çağrıyla. Kuyrukta bekleyen `listen` thread'ini o başlatır.
- `Desk`'in tek bir mutex'i vardır. Onu tutarken kimse Amazon'a ya da veritabanına sormaz.
- Bir geliştiricinin bütün mailleri, hangi sunucudan gelirse gelsin, main'de tek sırada durur (`ready mail <geliştirici>` ile `db::line_up`). Sınırlar ancak böyle tutar ve bir token ancak böyle bir kez gider. Sıra, Amazon'a sorulmadan önce biter.

## 5. Nasıl bozulur ve nasıl toparlanır

| Ne olur | Sunucu ne yapar |
|---|---|
| Mail sunucusu yok, girişi ya da göndereni reddediyor, ya da gün dolu | Hesap 5, 10, 20, 40 ve sonra 60 dakika dinlenir. Mailleri deneme hakkı kaybetmez |
| Bir mail şimdilik reddedildi | 1, 2, 4, 8 diye 60 dakikaya kadar sonra yeniden, 8 deneme |
| Bir mail kesin reddedildi | `failed`. Reddedilen bir metnin 3 denemesi vardır |
| Art arda üç ayrı mailin metni reddedildi | Kodun gönderdikleri 30 dakika dinlenir, oyuncuların kodları devam eder |
| Metnin tamamından sonra cevap yok | `unsure`. Bir kod bir dakika sonra bir kez daha gider, başka bir mail asla |
| Bir müşterinin bir saatte beş reddedilen girişi | Son derdi giriş olan hesapları ve denemeleri bekler |
| Veritabanına ulaşılamıyor | Sonuçlar bellekte kalır ve sonra yazılır |
| Veritabanının hiç almadığı bir sonuç | Ulaşmış olabilecek mailler `unsure` olur ve bir daha gitmez |
| Bir mail, şablonunda olmayan bir dilde bekliyor | Şablonun ilk dilinde gider |
| Yüksekliği olan bir resim burada açılamıyor, renk başına on altı bitlik biri gibi | Olduğu gibi gider, onu mail uygulaması keser |
| Bir QR kodun logosu yok | Kod onsuz gider, aynı şekilde okunur |
| Bir hesap kaldırıldı | Bekleyen mailler başarısız olur; yolda olan `unsure` olur ve sonucu bilinene kadar key'ini tutar |
| Main'e ulaşılamıyor | Ansekai adreslerinin mailleri 20 saniye bekler ve deneme hakkı kaybetmez. Yeniden sorulunca main maili token'ından tanır |
| Amazon cevap vermiyor | Üç mailden sonra 30 saniye kimse sormaz, sonra tek bir mail onun geri gelip gelmediğini öğrenir |
| Mailin tamamı Amazon'daydı ve evet demedi | Bir kod 20 saniye sonra bir kez daha gider. Başka her şey `unsure` olur ve yeniden gönderilmez |
| Amazon bir maili reddediyor | Main önce tenant'a ve hesabımıza bakar, iki bakış da son iki dakikadan olmalıdır. Yalnız ikisi de yolundaysa sorun maildedir ve mail `text` ile `failed` olur |
| Amazon bir geliştiriciyi durduruyor | Bütün mailleri bekler ve geliştirici bunu duyar. Main beş dakikada bir bakar ve Amazon bırakınca o da bırakır |
| Hesabımızda ya da alan adımızda sorun var, ya da Amazon art arda üç kez durumlarını söylemiyor | Amazon üzerinden giden bütün mailler bekler ve admin bir uyarı alır |
| Admin bir oyunun adını kapatıyor ya da adresleri kapatıyor | Text mailleri yeni bir adı ya da anahtarı bekler, en çok üç gün. Oyunun bağlı bir hesabı varsa bunu main'den duyan bir kod ve her yeni mail oradan gider |
| Geri dönenleri kimse duymuyor | Text mailleri ve denemeler bekler, kodlar devam eder. Bir saat susan bir kuyruk ve 26 saattir geri gelmeyen bir kontrol uyarı verir |
| Bir mail gittikten sonra main'in veritabanına ulaşılamıyor | Main bunu bellekte tutar ve sonra yazar |
| Kodları Ansekai adresinden giden bir oyunun planı bitiyor | Kodları oyunun bağlı bir hesabı gönderir, yoksa oyuncular `mail_off` duyar |
| Anahtar dosyası başka biri | Hiçbir parola açılmaz, hesap `password` aşamasıyla bir saat dinlenir ve bağlantı kurulmaz |
| Sunucu duruyor | Yeni mail almaz, yoldakilerin 8 saniyesi vardır, `post::send` içindekilerin 6 saniye daha, başlamayanlar satırlarında bekler. Ondan sonra `main.cpp` sayacı bir kez daha yazar, böylece son mailler de faturaya girer |
| Sunucu öldü | Aldığı mailler 15 dakika sonra yeniden serbesttir. İki kez ölümüne yol açan bir oyun dinlenir (`core/crashes.cpp`) |

## 6. Güvenlik sınırları

- **Kim bir şeyi değiştirebilir.** Yalnız sahibin kendisi: `caller_of`, `Authorization` başlığı olan her isteği ve bir node'da giriş yapmış bir insan için verilmemiş bileti reddeder. Başka bir hesap 404 alır. Her tür değişiklik sahibe sitenin bir mailiyle söylenir, on dakikada en çok üç kez.
- **Parola.** Sunucunun anahtar dosyasıyla, hesabın id'si, host, port ve kullanıcı adıyla birlikte AES-256-GCM ile kilitlenir (`locked_text`). `login_of` onu yalnız tam olarak bunlar için açar. Hiçbir route'un cevabında yoktur.
- **Bir soket nereye gider.** Her soketin adresine açılırken bakılır (`open_socket`, `may_connect`): yalnız herkese açık internetin IPv4'ü, bir mail için bir adres. Adın daha önce söylediği bir şey sayılmaz.
- **Bir mail sunucusu ne yapabilir.** Girişten önce TLS 1.2 ya da yenisi ve o ada ait bir sertifika gerekir, TLS'ten önceki cevaplar unutulur, yalnız PLAIN ve LOGIN konuşulur, giriş istemeyen bir sunucu metni almaz. Bir konuşmanın 30, metnin cevabının 120 saniyesi, bir maile verilen bütün cevapların 64 KiB'ı vardır. Sözleri asla gösterilmez ya da saklanmaz, yalnız üç rakam.
- **Bir maile ne girer.** Her adres, satır ve ad kaydedilirken ve `write_letter` içinde yeniden `forms.cpp`'den geçer. Her gövde base64'tür. HTML yalnız `page.cpp` içinde yazılır ve her metin `html_text`'ten geçer. Bir görünüm altı rakamlı bir renk, sınırları olan bir sayı ya da bir yazı tipinin adı gibi birkaç sabit kelimeden biridir; bir stile başka hiçbir şey ulaşmaz. `player` türündeki bir değere, link'e dönüşmesini önleyen işaretler konur.
- **Bir resim nereden gelir.** Ya mailin içindeki bir PNG'dir ya da geliştiricinin adını verdiği bir host'ta bir `https` adresinde durur. Bir değer, yalnız `picture` türündeki bir parametre olarak ve yalnız örneğinin host'unda adresin tamamı olabilir (`picture_from`).
- **Bir QR kod ne taşır.** Bir telefonun kamerası adrese benzeyen her şeyi açar. Bu yüzden bir kod, arkasında `link` türünden değerlerle geliştiricinin bir host'una giden bir link ya da harf, rakam, boşluk, `-` ve `_`'den oluşan bir metin taşır. İçinde değerler varken yeniden bakılır (`filled_qr`). Bir oyuncunun yazdığı asla girmez ve kodun taşıdığı şey, resminin alt metninde ve mailin metin sürümünde durur.
- **Sunucunun açtığı resimler.** `read_png` önce kenarlara bakar, en çok 1200 nokta, ve tam olarak onların istediği kadar bayta açar ya da hiç açmaz.
- **Kodlu maillerin sözleri.** Sunucunundurlar ve hiçbir tabloda yokturlar. Bir tasarım, geliştiricinin yazdığı bir metni, bir parametreyi, bir QR kodu ya da bir adresten gelen bir resmi almaz. Beş sözün her biri tam bir kez, arkasındaki renkle yeterli karşıtlıkla (`kReadable`) durur; resimler ve boşluklar onları birbirinden uzağa itemez (`kFarthestApart`).
- **Paneldeki resimler.** `GET /api/game/mail/image` bir resmi yalnız sahibin kendisine verir. O, bu sunucunun bir araya getirdiği bir PNG'dir; `nosniff` ve hiçbir şeyi çalıştırmayan bir politikayla gider.
- **Sunucu kodu ne öğrenir.** Asla bir adres değil. Kodun mailleri yalnız oyuncunun kanıtladığı bir adrese gider ve istemiyorum diyen birine asla gitmez.
- **Mailin altındaki linkler.** 256 bitlik rastgele bir anahtarları vardır, bu sunucunun bir anahtarıyla kilitlidir. Birini açmak hiçbir şeyi değiştirmez. Link, mailin gittiği posta kutusundan söz eder.
- **Main'e kim mail verir.** Yalnız ağdaki bir sunucu, imzalı bir çağrıyla ve yalnız kendinde yaşayan oyunlar için. Geliştirici ya da gönderen adres hakkında söylediği sayılmaz. Main ikisini de kendi veritabanından okur.
- **Bir Ansekai adresi ne söyler.** Bize, bir role ya da bir markaya benzeyen bir ad reddedilir, başka alfabelerin harfleriyle, işaretli harflerle ya da benzeyen rakamlarla yazılmış olsa da (`closed_name`, `closed_sender`). Bir adla mail göndermiş oyun o adı hep tutar. Hiçbir bağlı hesap bizim alan adımızın altında duramaz.
- **Bir adresi ne kanıtlar.** Bağlı bir hesap geliştiricinin mail sunucusudur. Bu yüzden oradan giden bir kod adresi bize değil geliştiriciye kanıtlar. Geliştiricinin sözlerini taşıyan mailler bir Ansekai adresinden ancak onu bir Ansekai adresinin kodu ya da Google kanıtladıysa gider. Onu diğer yolla kanıtlamış bir oyuncu bunu bir kez daha yapabilir (`players/codes.cpp`, `again`).
- **Bir yabancı ne alır.** Kimsenin kanıtlamadığı bir adrese giden kod, konusunda oyunun adını, gönderen adını ve geliştiricinin bir resmini göstermez. Bir posta kutusu bütün oyunlardan günde on tane alır, sonra saatte bir.
- **Kim deneme alır.** Geliştirici ve yalnız bu sunucunun yapabildiği bir linkin arkasındaki sayfada kabul etmiş insanlar. Davette geliştiricinin hiçbir sözü yoktur. Cevaplar da yalnız aynı insanlara gider.
- **Main oyuncular hakkında ne tutar.** Ne bir adres ne bir mailin metni, yalnız aynı posta kutusunun yeniden verdiği bir HMAC.
- **Amazon'un anahtarı.** Yalnız main'de, sunucunun ayarlarındadır. Yalnız bu alan adından gönderebilir ve bu kuyruğu okuyabilir ([deploy/ses.sh](../../../deploy/ses.sh)). Node'larda yoktur.
- **Loglar.** Bu modülün log satırları oyunu ya da bir mailin numarasını söyler, bir oyuncunun adresini asla. `reason` bir veritabanı hatasının metnini, satır gösteren kısmından önce keser.

Diğer modüllerle bütün resim [tehdit modelindedir](../../../THREAT_MODEL.tr.md).

## 7. Sınırlar

| Sınır | Değer | Nerede |
|---|---|---|
| Bir oyunun bağlı hesapları | Solo 1, Studio 5, Live ve limitsiz bir sunucu 100, diğer planlar adminin yaptığı gibi | planın `mail_accounts` değeri (`auth/plans.hpp`), `kMostAccounts` |
| Portlar | 465, 587, 2525 | `kPorts` |
| Aynı anda gönderen hesaplar | bir oyunun 2, bir müşterinin 6 | `kOfGame`, `kOfOwner` |
| Bir bağlantıdaki mailler | 5, yavaş bir hesapta 1 | `kBatch` |
| Kodun bir dakikadaki mailleri | bir Solo müşterisinin bütün oyunlarıyla 10, diğerlerinin bir oyununun 60 | `kSoloPace`, `kPace` |
| Kodun bir oyuncuya mailleri | günde 10 | `kPlayerADay` |
| Bekleyen mailler | bir Solo müşterisinin 1000, diğerlerinin 10000. Ansekai adresleri için üç günün text mailleri kadar, en çok 10000 | `kWaitingSolo`, `kWaiting`, `kLifeDays` |
| Bir hesabın gününün payı | kodun mailleri %80'de, kanıtlanmamış adreslere kodlar %90'da durur | `kSharePlayers`, `kShareUnproven` |
| Kodun bir mailinin ömrü | 3 gün | `kLife` |
| Bir oyunun şablonları, resimleri | 50, 100 | `kMostTemplates`, `kMostImages` |
| Bir şablonun parçaları, yan yana duran parçaları, parametreleri | 30, 3, 20 | `kMaxParts`, `kMaxBeside`, `kMaxParameters` |
| Diller, tek dildeki ve hepsindeki metinler | 20, 64 KB, 160 KB | `kMaxLanguages`, `kMaxTexts`, `kMaxAllTexts` |
| QR kodlarının logolarıyla bir şablonun resimleri, resimlerin durduğu yerler | 3, 10 | `kMaxImages`, `kMaxPictures` |
| Bir şablonun QR kodları, birinin taşıdığı | 3, 200 bayt | `kMaxQrs`, `kMaxQrText` |
| Bir resim | 200 KB, her kenarda 1200 nokta, mailde 1000 nokta yükseklik | `kMaxImageBytes`, `kMaxPictureSide`, `kHighestPicture` |
| Bir şablonun resimleri birlikte, saklandıkları ve mailin taşıdığı haliyle | 300 KB | `kMaxImagesOfMail` |
| Bir parçanın bir resme verdiği yükseklik | 600 nokta | `template.cpp` içindeki `kinds()` |
| Bir QR kodun arkasındakiyle karşıtlığı | en az 3, ve daha koyu | `kScannable` |
| Bellekte tutulan resimler | 16 MB | `kMaxKept` |
| Kodlu bir mailin resimleri ve boşlukları | birlikte 700 nokta | `kFarthestApart` |
| Bir mail | 95 KB HTML, 400 satır | `kMaxMail`, `kMaxLines` |
| Bir oyunun Ansekai adresleri | 1 | migration'daki `game_mail_accounts_ready` |
| Ansekai adreslerinden günlük mail | Solo 0, Studio 1000, Live ve limitsiz bir sunucu 10000, diğer planlar adminin yaptığı gibi, ya da onaylanan bir sayı | planın `mail_day` değeri (`auth/plans.hpp`) |
| Onlardan denemeler | bir geliştiricinin günde 100, bir tester'a 5 | `kTestsADay`, `kTestsATester` |
| Tester'lar, davetler | 10, günde 10. Bir adrese günde bir | `kMostTesters`, `kInvitesADay` |
| Kanıtlanmamış adreslere kodlar | bir geliştiricinin dakikada 30, bir posta kutusuna günde 10 | `kUnprovenAMinute`, `kUnprovenAMailbox` |
| `unsure`'dan sonra bir kodun bir kez daha gitmesi | 20 saniye sonra, bir kez | `sender.cpp` içindeki `kOnceMore` |
| Herkesin freni için bir geliştiriciden sayılan posta kutuları | 9 | `kStopBounces` eksi bir |
| Amazon'daki hız | bir saniyede aldığının %90'ı, son üçte biri kodlar için | `post.cpp` içindeki `kPace` |
| Main'e giden bir mail | 600 KB, 8 saniye | `ready.cpp` içindeki `kMaxBody`, `kPatience` |
| Panel, bir sahip için | saatte 60 değişiklik ve 10 deneme, bir Ansekai adresiyle 100 deneme, dakikada 240 tasarım, QR kodlu 60 önizleme, 120 bakış ve 600 resim, 10 dakikada 120 kaydedilen şablon | `routes.cpp` |
| Bir linkin düğmeleri | dakikada 30 | `kPresses` |

## 8. Nasıl test edilir

- `backend/tests/game_mail_test.cpp`: biçimler, özel aralıkların iki ucu ve komşularıyla koruma, test sunucusunun ayarı, iki biçimin de her alanı yanlış şablonları, diller, görünümler, kodlu maillerin sözleri, linkler, bir mailin boyutu, her baytı değiştirilmiş resimler, bir mailin taşıyabildiği başlıklar, Ansekai adreslerinin adları, bir günün mailleri ve Amazon için imza.
- `backend/tests/mail_pictures_test.cpp`: yazılıp geri okunan PNG'ler, bozuk olanlar, kesilenler ve küçültülenler, başka bir kütüphaneninkiyle karşılaştırılan bir QR kod, bir kameranın gördüğü haliyle her şekil, bir mailin taşıdığı resimler, başka yere götürmeye çalışan değerler ve bir QR kodun, bir yazı tipinin ve bir adresten gelen resmin her yanlış alanı.
- `backend/tests/fuzz/picture_fuzz.cpp`: resim olarak herhangi baytlar; açılır, yeniden yazılır, kesilir ve bir QR koda çizilir.
- `backend/tests/e2e/game_mail.py`: gerçek bir sunucu, kötü alışkanlıkları olan bir mail sunucusu (`mailserver.py`), Web SDK ve native SDK ile on sekiz test. Hesapları, göndermeyi, reddedilen girişleri, kodları, adres taşımayı, şablonları, dilleri, kodlu maillerin tasarımlarını, QR kodları ve resimleri, tercihleri, ele geçirilmiş bir hesabı, bir node'u, limitsiz bir sunucuyu, şeritleri, bir durmayı, kaldırılan bir hesabı ve şablon adlarını kapsar.
- `backend/tests/e2e/ready_mail.py`: Ansekai adresleri için, her imzayı kontrol eden, testlere ait bir Amazon (`amazon.py`) ile on test. Kontrolü ve anahtarı, adları, tester'ları, göndermeyi, bir adresi kimin kanıtladığını, planın ve anahtarın değişmesini, sınırları, Amazon'daki sorunları, frenleri ve bir node'daki oyunu kapsar.
- Bkz. [backend/tests/ARCHITECTURE.tr.md](../../tests/ARCHITECTURE.tr.md).

## 9. Nasıl eklenir ya da değiştirilir

1. **Şablona yeni bir parça.** Onu `Part::Type`'a, harfleri, görünümleri ve ilk değerleriyle `template.cpp` içindeki `kinds()`'a, HTML ve metin için `page.cpp` içindeki `Writer::cell`'e bir `case` olarak ekleyin. Her metin `html_text`'ten geçer. Unit teste ve maili aynı sayılarla çizen panel editörüne de ekleyin.
2. **Kodlu yeni bir mail.** Amacı `players/codes.hpp`'ye, sözlerini `code_words`'e, türü yeni bir migration ile `game_mails.type` CHECK'ine, adresi `take`'in seçtiği yere ekleyin. Hangi tasarımı taşıdığını `code_look` söyler; kendi tasarımı `kCodeKinds`'ta ve `mail_code_designs.kind` CHECK'inde bir tür ister.
3. **Kodun bir mailini reddetmek için yeni bir sebep.** Satır yazılmadan önce `place` içinde `refuse` ile döndürün, cümlesini `log_line`'a ekleyin ve kelimeyi SDK'ların belgelerine koyun.
4. **Başka bir sınır.** Sabitler `sender.cpp`, `order.cpp`, `templates.cpp`, `template.cpp`, `page.cpp`, `filling.cpp`, `picture.cpp`, `pixels.cpp`, `qr_picture.cpp`, `drawing.cpp` ve `routes.cpp` dosyalarının başında ve `qr.hpp` içindedir. Bir planın hesap sayısı ve günlük mailleri adminin yaptığı planda (`auth/plans.hpp`), Ansekai adreslerinin sınırları `post.cpp`, `testers.cpp` ve `ready.cpp` içindedir.
5. **Mail sayfası için yeni bir route.** `caller_of` ya da `designer_of`, `too_often` ile bir kural ve `RouteMode::Blocking` kullanın. Maillerin gittiği yeri değiştiriyorsa yolunu `tell_owner`'a ekleyin.
6. **Mailin altındaki satırlar için yeni bir dil.** `page.cpp` içindeki `kFoot`'ta bir satır, sağdan başlıyorsa `right_to_left` içinde adı.
7. **Yeni bir sütun.** Sonraki numarayla yeni bir migration. `game_id` taşıyan yeni bir tablo `games/games.cpp` içindeki `kTables`'a da girer.
8. **Yeni bir yazı tipi ya da bir QR kod için yeni bir şekil.** Bir yazı tipi, `page.cpp` içindeki `fonts()`'ta ve panelin `mail/fonts.ts`'inde birer satırdır. Bir şekil, `kQrDots` ya da `kQrEyes` içinde bir ad, `qr_picture.cpp` içinde çizimi ve `mail/qr-picture.tsx` içinde aynısıdır. Birim testi bütün şekilleri gezer.
9. **Bir Ansekai adresinin mailini bekletmek için yeni bir neden.** `post.cpp` içindeki `send` ya da `take`'te yeni bir kelimeyle `later` ya da `refused` döndürün ve cümlesini panelin `mail/words.ts` dosyasına ekleyin. Herkesi durduran biri `held_back`'e ve `admin_view`'a girer.
