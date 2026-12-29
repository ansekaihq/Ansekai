# backend-game-mail: oyunların oyuncularına mailleri

## Bu modül nedir

Ansekai bir oyun backend platformudur. Bir oyun oyuncularına yazmak ister: unutulan bir parola için kod, yeni bir adres için kod, bir hediye, haberler. Bu mailler sitenin mail sunucusundan gitmez. Geliştirici oyuna kendi mail hesaplarını bağlar ve bu modül onlar üzerinden gönderir. Ya da oyun bizden bir adres alır, `moonfall@ansekai.games` gibi, ve mailleri Amazon SES üzerinden gider.

Beş iş yapar:

- **Hesaplar.** Plana göre bir oyun için bir, beş ya da yüz adres. Parola kilitlidir ve bir daha gösterilmez.
- **Ansekai adresleri.** Sunucu ve parola olmadan, bizim alan adımızın altında bir oyun için bir ad. Bir günde ne kadar gideceği plana bağlıdır, diğerlerine zarar veren şey durdurulur.
- **Kodlar.** Parolasını unutan, adresini kanıtlayan ya da başka bir adrese geçen oyuncu bir kod alır. Bu maillerin sözleri sunucunundur, nasıl göründüklerini oyun tasarlar.
- **Sunucu kodunun mailleri.** `ansekai.mail.send`, geliştiricinin panelde parçalardan kurduğu bir şablonu, kodun seçtiği dilde gönderir.
- **Tercihler.** Böyle her mailin altında oyuncu bu tip maili ya da bu adresten gelen her şeyi kapatabilir.

Akılda kalması gereken tek fikir: **veritabanı tek bir thread'dedir, mail sunucularıyla başka thread'ler konuşur.** Bir mail `game_mails` tablosunda bir satırdır. Gönderici birkaç satır alır, mailleri yazar ve bir mail sunucusundan başka bir şey bilmeyen bir thread'e verir. Böylece bir dakika susan bir mail sunucusu yalnız kendi maillerini bekletir.

Bir Ansekai adresi aynı kuyruğu ve aynı mektupları kullanır. Ama mailleri teker teker main'e gider ve **Amazon'la yalnız main konuşur**: anahtar ondadır ve bütün oyunların birlikte ne gönderdiğini o bilir.

[backend-mail](../backend-mail/README.md) ile karıştırmayın: o, sitenin geliştiricilere giden mailleridir. İkisinin kendi tablosu, thread'i ve girişi vardır.

## Sistemde nerede durur

```
panel (sahip)     -> routes.cpp  -> hesaplar, şablonlar, kodların görünümü
oyun istemcisi    -> players/codes.cpp -> add_code   -+
Luau, Kumi        -> plugins/vm.cpp -> order.cpp     -+-> game_mails -> sender.cpp -> geliştiricinin mail sunucusu
                                                                         |
                                             Ansekai adresi              +--> ready.cpp -> main'de post.cpp -> ses.cpp -> Amazon SES
maildeki oyuncu   -> choices.cpp -> mail_refusals
maildeki tester   -> testers.cpp -> mail_testers
```

- **Kim çağırır.** `src/main.cpp` (`configure`, `run`, route'lar ve `post`'un aynıları), `src/players/codes.cpp` (`code_account`, `add_code`, `wake`), `src/players/routes.cpp` (`strict_address`), `src/plugins/vm.cpp` (`place`, `log_line`), `src/rooms/remote_data.cpp` (`log_line`), `src/network/homes.cpp` (`tell_owner`, `forget_logins`, `below_ours`, `try_again`), `src/games/routes.cpp` (`forget_logins`, `release_name`), `src/billing/billing.cpp` (yeni bir plandan sonra `try_again`).
- **Neyi çağırır.** `db::Database`, `db::Transaction` ve `db::line_up`, `site::secrets` (parolayı kilitler, anahtar yapar), `site::settings`, `auth::find_plan`, `players::codes::code_of`, `content::valid_language`, `core::ThreadPool`, `core::crashes`, `limits::Limiter`, `mail::send_to_user` (sahibe bildirim), `rooms::network::call` (bir node main'e sorar), `network::homes::push_user`, `site::aws` (Amazon'a giden çağrıları imzalar), `site::alerts`, `usage::over_limit` ve `usage::meter`, libcurl ve zlib.
- **Hangi sunucuda.** Bağlı hesaplara ait her şey oyunun home'undadır. Bir Ansekai adresinin kuyruğu home'da, adları, sınırları ve Amazon'a giden yolu main'dedir. Bir node'daki oyun için main panelin isteklerini iletir ve sahibe bildirimi gönderir. Başka bir sunucudaki oda home'a sorar.

## Dosyalar

| Dosya | Ne tutar | Rehberde nerede |
|---|---|---|
| `forms.hpp`, `forms.cpp` | Katı adresler, host'lar, satırlar, adlar, başlıklar | [bölüm 1](part-1.md#formshpp-ve-formscpp-her-metin-için-tek-bir-katı-biçim) |
| `guard.hpp`, `guard.cpp` | Bir soketin nereye açılabileceği, test sunucusu | [bölüm 1](part-1.md#guardhpp-ve-guardcpp-bir-bağlantı-nereye-gidebilir) |
| `smtp.hpp`, `smtp.cpp` | `Watch`, `Connection`, `Outcome` | [bölüm 1](part-1.md#smtphpp-ve-smtpcpp-tek-bir-mail-sunucusuyla-konuşma) |
| `letter.hpp`, `letter.cpp` | Bir mailin baytları, kodların ve denemelerin sözleri | [bölüm 1](part-1.md#letterhpp-ve-lettercpp-bir-mailin-baytları) |
| `template.hpp`, `template.cpp` | Şablonu okur ve kontrol eder, bir mailin dilini seçer | [bölüm 1](part-1.md#templatehpp-ve-templatecpp-parçalar-mail-olur) |
| `page.cpp` | Bir mailin HTML'ini ve metnini yazar, yazı tiplerini bilir | [bölüm 1](part-1.md#pagecpp-bir-mailin-htmli-ve-metni) |
| `filling.hpp`, `filling.cpp` | Metinlerdeki, adreslerdeki ve QR kodlardaki değerler, renkler | [bölüm 1](part-1.md#fillinghpp-ve-fillingcpp-bir-metindeki-değerler-ve-renkler) |
| `picture.cpp` | PNG temizler | [bölüm 1](part-1.md#picturecpp-temiz-bir-png) |
| `pixels.hpp`, `pixels.cpp` | Bir PNG'nin noktalarını okur ve yazar, bir resmi keser ve küçültür | [bölüm 1](part-1.md#pixelshpp-ve-pixelscpp-bir-resmin-noktaları) |
| `qr.hpp`, `qr.cpp` | Bir metni QR kodun karelerine çevirir | [bölüm 1](part-1.md#qrhpp-ve-qrcpp-bir-metin-qr-kod-olur) |
| `qr_picture.cpp` | Bir QR kodu şekilleri, renkleri ve logosuyla çizer | [bölüm 1](part-1.md#qr_picturecpp-bir-qr-kodun-çizimi) |
| `drawing.cpp` | Tek bir mailin taşıdığı resimleri yapar, sonraki mailin yeniden isteyeceğini saklar | [bölüm 1](part-1.md#drawingcpp-tek-bir-mailin-resimleri) |
| `accounts.hpp`, `accounts.cpp` | Bir oyunun mail hesapları | [bölüm 2](part-2.md#accountshpp-ve-accountscpp-bir-oyunun-mail-hesapları) |
| `templates.hpp`, `templates.cpp` | Saklanan şablonlar, sürümler, resimler, kodların görünümü | [bölüm 2](part-2.md#templateshpp-ve-templatescpp-veritabanında-şablonlar-ve-resimler) |
| `order.hpp`, `order.cpp` | `ansekai.mail.send` | [bölüm 2](part-2.md#orderhpp-ve-ordercpp-sunucu-kodunun-bir-maili) |
| `choices.hpp`, `choices.cpp` | Oyuncunun mailleri kapattığı sayfa | [bölüm 2](part-2.md#choiceshpp-ve-choicescpp-bir-oyuncunun-kapattıkları) |
| `sender.hpp`, `sender.cpp` | Kuyruk ve gönderen thread | [bölüm 2](part-2.md#senderhpp-ve-sendercpp-gönderen-thread) |
| `routes.hpp`, `routes.cpp` | Panelin Mail sayfası ve bir oyunun ayarlarındaki Mail | [bölüm 2](part-2.md#routeshpp-ve-routescpp-paneldeki-mail-sayfası) |
| `ready.hpp`, `ready.cpp` | Bir oyunun home'undaki Ansekai adresi ve maillerinin main'e giden yolu | [bölüm 3](part-3.md#readyhpp-ve-readycpp-bir-oyunun-homeunun-bildikleri) |
| `post.hpp`, `post.cpp` | Main'in tarafı: adlar, sınırlar, cevaplar, geri dönenler | [bölüm 3](part-3.md#posthpp-ve-postcpp-mainin-tarafı) |
| `post_routes.cpp` | Geliştiriciler, admin ve diğer sunucular için route'ları | [bölüm 3](part-3.md#post_routescpp-bunun-routeları) |
| `testers.hpp`, `testers.cpp` | Kimin deneme aldığı ve bir davetin sayfası | [bölüm 3](part-3.md#testershpp-ve-testerscpp-deneme-maili-alan-insanlar) |
| `small_page.hpp`, `small_page.cpp` | Maillerdeki linklerin arkasındaki küçük sayfalar | [bölüm 3](part-3.md#small_pagehpp-ve-small_pagecpp-maillerdeki-linklerin-arkasındaki-sayfalar) |
| `ses.hpp`, `ses.cpp` | Amazon SES'e ve kuyruğuna yapılan çağrılar | [bölüm 3](part-3.md#seshpp-ve-sescpp-amazona-yapılan-çağrılar) |

Başlıklar `backend/include/ansekai/game_mail/`, kaynaklar `backend/src/game_mail/` klasöründedir. Migration'lar: `188_game_mail.sql` ile `194_mail_accounts_apart.sql` arası, `197_mail_languages.sql` ve `206_ready_mail.sql`. Testler: `backend/tests/game_mail_test.cpp`, `backend/tests/mail_pictures_test.cpp`, `backend/tests/fuzz/picture_fuzz.cpp` fuzzer'ı, `mailserver.py` ile `backend/tests/e2e/game_mail.py` ve `amazon.py` ile `backend/tests/e2e/ready_mail.py`. Biletler ve kodların kendisi players modülündedir, bkz. [codes.cpp](../backend-players/part-1.md#backendsrcplayerscodescpp-biletler-ve-kodlar).

Mimari: [backend/src/game_mail/ARCHITECTURE.tr.md](../../../backend/src/game_mail/ARCHITECTURE.tr.md). İngilizce: [../../en/backend-game-mail/README.md](../../en/backend-game-mail/README.md).

## Ana kavramlar

- **Bağlı hesap ve Ansekai adresi.** İlki geliştiricinin bağladığı mail hesabı (`own`), ikincisi bizim alan adımızın altındaki bir ad (`ready`). Yalnız "hesap" yazıyorsa bağlı hesap demektir.
- **Denenmiş.** Bağlı bir hesap, bir deneme ulaşmadan oyunculara hiçbir şey göndermez. Yeni bir sunucu, giriş ya da adres yeni bir deneme ister.
- **Ana hesap.** Kodlar ve kodun adres söylemeyen her maili onunla gider.
- **Gün.** Bağlı bir hesap için sağlayıcının günde kaç mail aldığını sahip söyler. Kodun mailleri yüzde 80'de, kimsenin kanıtlamadığı adreslere kodlar yüzde 90'da durur, gerisi kanıtlanmış adresi olan oyunculara kalır.
- **Şeritler.** Hızlı, yavaş ve deneme thread'leri. Yeni bir hesap yavaş şeritte başlar.
- **Dinlenme.** Gönderemeyen bir hesap 5 dakika, sonra her seferinde daha uzun bekler. Mailleri deneme hakkı kaybetmez.
- **Emin değil (`unsure`).** Mail sunucusu metnin tamamını aldı ve hiç cevap vermedi. Yalnız bir kod yeniden gider.
- **Key.** Kod bir maile bir key verir; aynı key aynı oyuncuya bir ay boyunca ikinci kez bir şey göndermez.
- **Diller.** Bir şablonun tek tasarımı ve en çok 20 dilde metinleri vardır. Kod bir dil ister, o dil yoksa ne olacağını şablon söyler: mail ilk dilde gider ya da `no_language` ile hiç gitmez.
- **Satırlar.** Bir mailin parçaları satırlarda durur, en çok üçü yan yana. Her parçanın kendi görünümü vardır: yazı tipi, renk, boyut, köşeler, boşluk, genişlik, yükseklik.
- **Yazı tipleri.** Mailin tamamı ve bir parça için sabit bir ad listesi. Mail uygulamaları yazı tipi yüklemez, bu yüzden listede telefonlarla ve bilgisayarlarla gelenler vardır.
- **QR kodlar.** Bir mail hiçbir şey çalıştırmaz, bu yüzden her birini sunucu bir PNG olarak çizer. Bir link ya da bir kod taşır. İçinde bir parametre varsa her oyuncu kendininkini alır.
- **Bir resmin iki yeri.** Biri mailin içinde gider ve hemen oradadır. Diğeri bir `https` adresinde durur ve onu mail uygulaması yükler.
- **Roller.** Kodlu bir mailin tasarımı, sunucunun her sözünün nerede durduğunu ve nasıl göründüğünü söyler, ne dediğini asla.
- **Katı biçimler.** Her metin kaydedilirken ve gönderilirken kontrol edilir.
- **Üç rakam.** Bir mail sunucusunun cevabından yalnız sayısı saklanır ve gösterilir.
- **Dört cevap.** Main, bir Ansekai adresinin mailine `sent`, `refused`, `later` ya da `unsure` der. `later` maile hiçbir şey kaybettirmez, `unsure`'dan sonra bir kod bir kez daha gider.
- **Basamaklar.** Bir Ansekai adresinin günü, bir geliştiricinin bütün oyunları için sayılır. Kodun mailleri yüzde 75'te, kimsenin kanıtlamadığı adreslere kodlar yüzde 90'da durur, gerisi kanıtlanmış adresi olan oyuncular içindir.
- **Kanıtlanmış.** Bir kodu yazan oyuncu adresini kanıtlamıştır. Bağlı bir hesaptan giden kod geliştiricinin mail sunucusundan geçer, bu yüzden bir Ansekai adresi için yalnız bir Ansekai adresinden gelen kod ya da Google sayılır.
- **Tester'lar.** Bir Ansekai adresinin denemeleri yalnız geliştiriciye ve bunu kabul etmiş insanlara gider.
- **Frenler.** Çok fazla mail geri döner ya da spam sayılırsa bir geliştiricinin mailleri ya da herkesin maillerinin bir kısmı bekler.

## Yeni başlayan için okuma sırası

1. Bu sayfa, sonra [bölüm 1](part-1.md#baştan-sona-nasıl-çalışır), [bölüm 2](part-2.md#baştan-sona-nasıl-çalışır) ve [bölüm 3](part-3.md#baştan-sona-nasıl-çalışır) içindeki "Baştan sona nasıl çalışır".
2. `order.cpp`: bir mailin bütün kurallarını görmenin en kısa yolu.
3. `sender.cpp`: `run`, `look_for_mails`, `take`, `send_all`, `settle`.
4. `smtp.cpp`: `send_once`, `hear`, `give`.
5. `forms.cpp`, `template.cpp`, `drawing.cpp`, `page.cpp` ve `letter.cpp`: bir mail nasıl yazılır.
6. `choices.cpp` ve `routes.cpp`.
7. Ansekai adresleri için: `ready.cpp`, sonra `post.cpp` içinde `send`, `take` ve `judged`, sonra oradaki `run`.
8. Hatalar, güvenlik ve sınırlar için [ARCHITECTURE.tr.md](../../../backend/src/game_mail/ARCHITECTURE.tr.md), sonra `backend/tests/e2e/game_mail.py` ve `ready_mail.py`.
