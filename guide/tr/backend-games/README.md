# backend-games: modül dizini

## Bu modül nedir

Ansekai, oyun geliştiricileri için bir backend'dir. Tsunagi onun io_uring tabanlı ağ motorudur. Kura nesne deposudur (dosyalar). Kumi görsel/Luau betik sistemidir.

**Oyun** (game), bir geliştiricinin Ansekai içindeki tek bir projesidir. Sahibi olan geliştiriciye **owner** denir (`users` tablosunda bir satır). Bu modül (`backend-games`, kod `backend/src/games/` ve `backend/include/ansekai/games/` içinde) backend'in "oyun kaydı" kısmıdır. Dört iş yapar:

1. Oyunları oluşturur, listeler, kilitler, yumuşak siler ve temizler (purge). Sahibin planındaki **oyun limitini** uygular.
2. Her oyunun **modül** ayarlarını saklar (auth, data, realtime, plugins, storage, cache, content). Buradaki modül, oyunun kendi bağlantı ayarları (mode, delivery, encryption, key exchange, limits) olan bir özellik alanıdır.
3. Bunu HTTP rotaları olarak açar: `/api/games`, `/api/game/...` ve `/api/plan`.
4. Diğer modüllere küçük yardımcılar verir: `ANSEKAI_GAME_STOPPED` SQL makrosu, `plugin_key`, `find_game` ("bu owner bu oyuna sahip mi" kontrolü).

## Sistemde nerede durur

```
Panel (tarayıcı, owner)
      | HTTP JSON
      v
 games/routes.cpp  ---->  games/modules.cpp  ---->  PostgreSQL (games, game_modules, ...)
      |                        |
      |                        +--> players:: (token ve misafir ayarları)
      +--> games/games.cpp ----+--> auth::plan_or_free, usage::account_totals
      +--> games/limit.cpp ----+--> loops::stop_game, players::follow_hold
      +--> homes:: (network/homes: place, open_remote, stop_remote, push_user)
      +--> billing::, mail::, cache::drop_game, limits::parse_policy
```

Kim çağırır: web paneli (rotalar üzerinden), `main.cpp` (`add_routes`), sahiplik kontrolü için `find_game` kullanan birçok modül (data, storage, realtime, cache, plugins, loops, rooms, worlds, content, metrics, billing, usage, deploy keys), ayrıca `players`, `loops` ve `site` (`ANSEKAI_GAME_STOPPED` makrosu), `network/homes.cpp` (`purge_game`), `billing.cpp` ve `site.cpp` (`enforce_game_limit`).

Sözcükler: **main**, hesap veritabanını tutan merkez sunucudur. **node**, filodaki herhangi bir sunucudur. Oyunun **home**'u, onu çalıştıran tek node'dur; bölgeye göre bir kez seçilir. **plan**, hesabın fiyat seviyesidir. **Locked** (kilitli), oyunun planın oyun limitini aştığı anlamına gelir.

## Dosyalar

| Dosya | Ne tutar | Bölümde nerede |
|---|---|---|
| `include/ansekai/games/games.hpp` | `Game`, `CreateGame`, `ChangePlan`, `ANSEKAI_GAME_STOPPED`, yaşam döngüsü bildirimleri | [part-1](part-1.md#dosyalar) |
| `include/ansekai/games/modules.hpp` | `ModuleConfig`, `GameDetail`, modül ayar bildirimleri | [part-1](part-1.md#dosyalar) |
| `include/ansekai/games/routes.hpp` | `add_routes`, `module_json` | [part-1](part-1.md#dosyalar) |
| `src/games/games.cpp` | `list_games`, `create_game`, `change_plan`, `apply_game_limit`, `purge_game`, `refuse_stopped` | [part-1](part-1.md#dosyalar) |
| `src/games/limit.cpp` | `enforce_game_limit`, `stop_locked_games` | [part-1](part-1.md#dosyalar) |
| `src/games/modules.cpp` | izinli değerler, `find_game`, `set_module`, token/misafir/Google/SDK ayarları, `plugin_key` | [part-1](part-1.md#dosyalar) |
| `src/games/routes.cpp` | bütün `/api/game*` ve `/api/plan` işleyicileri | [part-1](part-1.md#dosyalar) |

Bölümün diğer başlıkları: [Nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır), [Ayarlar ve limitler](part-1.md#ayarlar-sabitler-ve-limitler), [Isıran şeyler](part-1.md#isıran-şeyler), [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir). Derin tasarım: [ARCHITECTURE.tr.md](../../../backend/src/games/ARCHITECTURE.tr.md).

## Ana kavramlar

- **Oyun limiti**: plan N oyuna izin verir. Fazla oyunlar silinmez, *kilitlenir* (durdurulur, ayarları donar). Owner hangilerinin açık kalacağını seçebilir (`keep_open`).
- **Hesap satırı kilidi**: kullanıcı satırında `SELECT ... FOR UPDATE`; iki istek son boş yeri alamaz.
- **Home ve pending**: başka node'daki oyun, o node da yazana kadar `pending`, sonra `ready` olur.
- **Yumuşak silme ve purge**: silme `deleted_at` yazar; 60 gün sonra `purge_game` veriyi siler. Kayıt ve kullanım faturalar için kalır.
- **Sahiplik kuralı**: her ayarlayıcı `owner_id` alır; başkasının oyunu ile olmayan oyun aynı cevabı verir.
- **Rotada doğrula, ayarlayıcıda sakla**: ayarlayıcılar rotaya güvenir; bazıları SQL dizisini kaçışsız kurar.

## Yeni biri için okuma sırası

1. [part-1](part-1.md#baştan-sona-nasıl-çalışır) içindeki giriş ve "Nasıl çalışır".
2. `games.hpp`, sonra `games.cpp` ve `limit.cpp` (yaşam döngüsü).
3. `modules.cpp` (izinli değerler ve sahiplik).
4. `routes.cpp`, önce `create` ve `change_module`.
5. [Isıran şeyler](part-1.md#isıran-şeyler), sonra [ARCHITECTURE.tr.md](../../../backend/src/games/ARCHITECTURE.tr.md).

İngilizce sürüm: [../../en/backend-games/README.md](../../en/backend-games/README.md).
