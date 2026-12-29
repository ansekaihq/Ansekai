# Mail modülünün mimarisi

Dosyalar: `backend/include/ansekai/mail/mail.hpp`, `backend/src/mail/mail.cpp`, tablo `mail_outbox` (`backend/migrations/047_mail_outbox.sql`, `166_codes_and_mail_order.sql`). Fonksiyon ayrıntıları: [guide part-1](../../../guide/tr/backend-mail/part-1.md). Dizin: [README](../../../guide/tr/backend-mail/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Kelimeler: Ansekai oyun backend platformudur; "main" merkezi sunucusudur (ana veritabanı ve panel); "template" bir mail türüdür. Oyunların oyuncularına mailleri, kendi kuyruğu, kendi thread'leri ve geliştiricilerin mail hesapları olan başka bir modüldür: [game_mail](../game_mail/ARCHITECTURE.tr.md). O modül bunu yalnız sitenin kendi mailleri için çağırır: bir oyunun mail hesabı değişti (`mail_account` ile `security_changed`), birine deneme maili almak isteyip istemediği soruluyor (`tester_invited`), günde daha çok mail isteği (`mail_limit_requested`, `mail_limit_decided`) ve bizim adresimizden giden mailler durdu (`ready_mail_stopped`).

## 1. Parçalar ve birbirleriyle konuşmaları

```
 istek thread'leri                       mail thread'i (main.cpp içinde jthread)
 -----------------                       ---------------------------------------
 mail::send / send_to_user               mail::run  (dakikada bir eski satırları siler)
     |  INSERT + öncelik                     |  4 send_all thread'i, her biri current() okur
     v                                       v
 [ mail_outbox ] <----- 5 al / UPDATE ---- send_waiting
                                             |- content_of  (şablon başına metin, en/tr)
                                             |- message_of  (header + MIME)
                                             |    |- html_of, plain_of, attachment/picture
                                             '- deliver     (libcurl SMTP)
```

`mail.cpp` içindeki katmanlar: (1) içerik (`content_of`), (2) üretim (`html_of`, `plain_of`), (3) MIME (`message_of`, `attachment`, `picture`, `base64`, `wrapped`, `header_text`, `mailbox_header`, `address_of`), (4) gönderim ve kuyruk (`priority_of`, `deliver`, `read_upload`, `send_waiting`, `send_all`, `run`). Herkese açık API sadece header'dır; gerisi anonim namespace içindedir.

## 2. Ana veri akışları

Gönderme (istek tarafı):
```
çağıran -> send(db, to, template, values)
            |- to içinde '@' yok      -> döner, hiçbir şey olmaz
            |- enabled() false        -> "mail off ..." loglanır, mail atılır
            '- INSERT mail_outbox (to_address, template, language = site::settings()->language, values,
                 priority 0 hesapların kodları, 1 kayıtlar, 2 gerisi; bir kodun expires_at'i = now() + minutes)
               DB hatası -> sadece loglanır ("couldn't wait"), fırlatılmaz
send_to_user: id ile SELECT email, display_name -> email yok: döner -> "name" eklenir -> send
```

Kuyruk turu (thread tarafı):
```
send_all (4 thread): mail beklediği sürece hemen yeniden, yoksa 3 sn sonra
send_waiting:
  UPDATE en fazla 5 satır (kBatch) için next_at = now() + 5 dk (satırı alma), FOR UPDATE SKIP LOCKED
    WHERE sent_at IS NULL AND next_at <= now() AND süresi dolmamış
    ORDER BY priority, id   (her 4. parti: ORDER BY id)
  her satır: values ayrıştır (bozuk JSON -> {}) -> content_of -> message_of -> deliver
     başarılı -> sent_at=now(), attempts+1, last_error=NULL
     hata     -> attempts+1, last_error=curl metni, next_at=now()+min(2^min(attempts,8),180) dk
run, dakikada bir:
  SİL: 30 günden önce gönderilmiş, 1 günden eski gönderilmemiş veya süresi dolmuş kod
```

## 3. Durum ve nerede durduğu

| Durum | Nerede | Ömrü |
|---|---|---|
| Kuyruk ve geçmişi | `mail_outbox` tablosu (id, to_address, template, language, values, attempts, next_at, sent_at, last_error, created_at, priority, expires_at; gönderilmemişler için kısmi indeks `mail_outbox_waiting`, `(priority, id)` üzerinde) | veritabanı, yeniden başlatmadan etkilenmez |
| SMTP ayarları | global `server` (`std::optional<core::Config>`) | bellek, `configure` ile konur |
| Logo baytları | `picture` içindeki static map, `ANSEKAI_SOURCE_DIR "/mail/logo.png"` dosyasından bir kez okunur | çıkışa kadar bellekte; değiştirmek için yeniden başlatmak gerekir |
| Mail metni | anında üretilir | saklanmaz (sadece template, language, values saklanır) |

## 4. Thread'ler ve kilitler

- `run` (`src/main.cpp` içinde bir `std::jthread`) `kSenders` (4) tane `send_all` thread'i başlatır, tabloyu da kendisi temizler. Her thread kendi bağlantısını kullanır: `db::thread_connection()`.
- İstek thread'leri `send` çağırır, kendi veritabanı nesnesiyle. SMTP'yi hiç beklemezler.
- `mutex`, `server`'ı korur (`configure` yazar, `current` kopya okur). `picture`'ın map'i için ayrı bir mutex'i vardır. `run` ve `send_all` ayrıca `condition_variable_any::wait_for` için yerel bir mutex tutar.
- Bir gönderici maillerini tek tek teslim eder; yavaş sunucu onun partisini geciktirir (mail başına `kTimeoutSeconds` = 20 sn), diğer üçünü değil.
- İki gönderici aynı satırı almaz: alma `FOR UPDATE SKIP LOCKED` kullanır ve `next_at` değerini `kClaimMinutes` ileri taşır; aynı veritabanındaki iki sunucu arasında da böyledir.

## 5. Nasıl bozulur, nasıl toparlanır

- SMTP kapalı veya reddediyor: satır kalır, `last_error` yazılır, artan beklemeyle yeniden denenir (2, 4, 8 ... en çok 180 dakika), 1 gün sonra silinir.
- Süreç yeniden başlar: hiçbir şey kaybolmaz, satırlar veritabanındadır. Bir göndericinin almış olduğu satırlar alma süresi bitince (5 dakika) gider.
- Gönderilemeden süresi dolan bir kod gönderilmez ve bir dakika içinde silinir.
- Mail kapalı (`smtp_host` boş): `send` maili atar ve sadece loglar; eski satırlar bekler ama `run` turları atlar. Kapalıyken atılan mailler sonraya kuyruğa alınmaz.
- `send` içinde DB hatası: loglanır, yutulur (mail, haber verdiği işi bozmamalı). `send_to_user` içinde kullanıcı sorgusu try dışında olduğu için hatası çağırana ulaşır.
- `send_waiting` içinde fırlayan hata (örneğin `values` içinde `value("minutes", 10)` ile okunan yanlış JSON türü): `send_all` içinde yakalanır ve `mail failed: ...` diye yazılır; o partinin satırları alma süreleri bitince yeniden boşa çıkar.
- Kapanış: döngüler süreç yaşadıkça çalışır, `main.cpp` süreci `std::_Exit` ile bitirir. Gönderilmemiş olan tabloda bekler.

## 6. Güvenlik sınırları

- Güvendikleri: `to` adresi için çağıran (sadece `@` var mı bakar; (unclear: `send` satır sonlarını silmez)), `notice` ve `alert` metinleri için çağıran (çevrilmez), `client_address` için `request.peer` (sunucu koyar; burada yönlendirme header'ları okunmaz).
- Kontrol ettikleri: `header_text`, `\r` ve `\n` yerine boşluk koyar, konu header ekleyemez; `escape` bütün dinamik metni HTML'e karşı korur; `greeting_name` adı en çok 32 bayt, herhangi bir alfabenin harfleri, rakam, boşluk, `-`, `'`, `_` ile sınırlar; işaretler, resimler ve metnin yönünü çeviren karakterler geçmez; STARTTLS modunda TLS zorunludur (`CURLUSESSL_ALL`, sessiz düşüş yok); `values` istisnasız ayrıştırılır.
- Plan başvurusu maili hesabı söyler, sahibinin yazdıklarını değil. Günde daha çok mail isteğininki de öyle.
- `admin_code` ve `admin_done`, kritik bir işin ne yaptığını söyler. Sözler `site/critical.cpp`'den hazır gelir, isteğin metinleri tek satırda tırnak içindedir; kod onların, hesabın, adresin ve zamanın altında durur.
- `tester_invited`, burada hesabı olmayabilecek ve hiçbir şey istememiş birine gider. İçinde geliştiricinin tek bir kelimesi yoktur, oyunun adı bile, ve geliştiricinin e-postasının yalnızca bir kısmı görünür (`account`). Alt satırı neden geldiğini söyler (`Content::why`).
- SMTP parolası `core::Config` içindedir ve sadece `smtp_username` boş değilse kullanılır.

## 7. Performans sınırları

`kRound` 3 sn, `kSenders` 4, bir alışta `kBatch` 5, `kClaimMinutes` 5, `kOldestEvery` 4, `kTimeoutSeconds` 20, `kMaxDelayMinutes` 180, `kGiveUpAfter` 1 gün, `kKeepSentFor` 30 gün, `kCleanEvery` 1 dakika. Mail beklediği sürece göndericiler ara vermez; yani mail sunucusunun hızında yan yana 4 mail gider ve her mail için ayrı bir curl bağlantısı açılır.

## 8. Nasıl test edilir

Bu modül için C++ birim test dosyası yok. (unclear: `backend/tests` içinde `mail.cpp`'yi doğrudan test eden bir şey yok; `backend/tests/auth_test.cpp` sadece `normalize_email` test eder.) Uçtan uca testler `backend/tests/e2e/harness.py` içindeki sahte SMTP sunucusunu kullanır (`FakeSmtp`, `mails`, `mail_to`, `mail_text`; port `SMTP_PORT`). `mail_to`, `accounts.py`, `website.py`, `alerts.py`, `billing.py`, `security.py`, `server_code.py` içinde kullanılır. `billing.py` ayrıca `notice` şablonlu `mail_outbox` satırlarını sayar. `admin_gate.py` içindeki `test_every_mail`, `templates` içindeki her türü iki dilde kuyruğa koyar ve geleni okur; `content_of` içinde dalı olmayan bir tür orada kalır. `accounts.py` içindeki `test_codes`, bir kodun bekleyen 300 maili geçtiğini ve süresi dolanın gönderilmediğini kontrol eder. Bkz. `backend/tests/ARCHITECTURE.md`.

## 9. Nasıl eklenir veya değiştirilir

1. Yeni mail türü: `mail.hpp` içindeki `templates` altına `kMyThing = "my_thing"` ekleyin; `content_of` içinde son `else`'ten önce yeni bir `else if` dalı yazın (konu, title, lines (ilki selamlama), facts, button/link, note; İngilizce ve Türkçe); bir kişinin beklediği bir mail `priority_of` içine de girer; olayın olduğu yerde `mail::send` veya `send_to_user` çağırın. `mail_to(address, "my_thing")` ile bir e2e kontrolü ekleyin.
2. Görünüm: `html_of` / `plain_of` değiştirin; dinamik parçalarda `escape` kalsın.
3. Yeniden deneme: `mail.cpp` başındaki sabitleri veya `send_waiting` içindeki `minutes` formülünü değiştirin.
4. Yeni dil: `content_of`, `tr = language == "tr"` üçlü ifadeleri kullanır; bunları bir tabloya çevirin, `html_of` alt bilgisini ve `send`'i güncelleyin.
5. SMTP modu: `deliver` ve `core/config.hpp` içindeki config alanlarını değiştirin.
6. Tablo değişikliği: yeni bir migration ekleyin; `047_mail_outbox.sql` dosyasını asla düzenlemeyin.
