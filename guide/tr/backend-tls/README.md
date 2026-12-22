# backend-tls: modül indeksi

## Nedir

Ansekai oyun backend'idir (main sunucu, node sunucuları, panel, oyunlar). Tsunagi onun io_uring ağ motorudur: soketlerde ham baytları taşır. TLS, HTTPS'in kullandığı şifrelemedir.

`backend-tls`, OpenSSL etrafında çok küçük bir sarmalayıcıdır (iki sınıf, yaklaşık 150 satır). Sadece şifreler ve çözer. Sokete hiç dokunmaz. Ona şifreli bayt verirsin, düz bayt alırsın, ya da tersi. Asıl ağ işini çağıran yapar. OpenSSL hiç bloklamadığı için Tsunagi ile uyumludur.

## Sistemde nerede durur

```
HTTP sunucusu (backend/src/http/server.cpp)   -- tek çağıran
        |  açılışta Context, her TLS bağlantısı için bir Session
        v
backend/src/tls/tls.cpp  (Context, Session)
        |
        v
OpenSSL (memory BIO, dosya tanıtıcısı yok)
```

- Kim çağırır: sadece `backend/src/http/server.cpp` (`backend/include/ansekai/http/server.hpp` içinde `tls_` üyesi var). WebTransport sunucusunun kendi sertifika kodu var (grep ile bulundu).
- Ne çağırır: sadece OpenSSL.

## Dosyalar

| Dosya | İçeriği | Bölüm |
|---|---|---|
| `backend/include/ansekai/tls/tls.hpp` | `Context` ve `Session` bildirimleri | [bölüm 1, başlık dosyası](part-1.md#dosyalar) |
| `backend/src/tls/tls.cpp` | OpenSSL kodu, `kChunkSize`, `kGroups` | [bölüm 1, kaynak](part-1.md#dosyalar) |
| sabitler ve sınırlar | ayar tablosu | [bölüm 1, ayarlar](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| tuzaklar ve tarifler | dikkat edilecekler, nasıl değişir | [bölüm 1, dikkat](part-1.md#dikkat-edilmesi-gerekenler) |

Daha derin tasarım: [ARCHITECTURE.tr.md](../../../backend/src/tls/ARCHITECTURE.tr.md).

## Anahtar kavramlar

- `Context`: tüm bağlantıların paylaştığı sertifika, anahtar ve ayarlar. İki PEM dosya yolundan bir kez kurulur. Yol kötüyse hata fırlatır.
- `Session`: tek bağlantının TLS durumu. Metotlar: `feed`, `write`, `close`, `output`.
- Memory BIO: OpenSSL'in bayt tamponu. Her `Session`'ın bir giriş, bir çıkış tamponu var.
- `feed`, `write` ve `close`'dan sonra her zaman `output()` gönder, yoksa el sıkışma takılır.
- `kGroups`: anahtar değişim listesi, önce hibrit kuantum sonrası (X25519MLKEM768), sonda klasikler.
- En düşük protokol TLS 1.2.

## Yeni biri için okuma sırası

1. [Bölüm 1 girişi](part-1.md#bu-bölüm-nedir) ve akış kısmı.
2. Başlık dosyası kısmı, sonra kaynak kısmı.
3. "Dikkat edilmesi gerekenler".
4. Sonra çağıran: `backend/src/http/server.cpp` içinde `tls->feed` ara.
