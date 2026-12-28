# jams: mimari

Sembol sembol belgeler: [guide/tr/backend-jams/part-1.md](../../../guide/tr/backend-jams/part-1.md). Dizin: [README](../../../guide/tr/backend-jams/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Nedir

Bu sunucunun desteklediği game jam'ler. Admin main'de bir jam oluşturur, katılımcı panelden katılır ve jam bitene kadar bir oyunluk fazladan yer alır. O yerdeki oyun jam'in limitlerini alır. Hesabın planı ve diğer bütün oyunları olduğu gibi kalır, hiçbir şey satılmaz.

## Parçalar

- `jams.cpp`: bir oyunun jam'inin eklediğiyle plan (`lifted`, `plan_of`), yerler (`place_of`, `put`), kodlar, `settle` (her oyunun ne aldığını yazar), `run` (main'de: jam'leri bitirir, bitişten önce mail atar; node'da: `end_here`).
- `itch.cpp`: itch.io'ya sorulan her şey: bir jam'in sayfası, gönderilen oyunların listesi, giriş.
- `routes.cpp`: herkese açık sayfanın, hesapların ve adminin route'ları, bir de panelin bir hesap (`standing_of`) ve bir oyun (`choice_of`) hakkında duyduğu.

Dışarısı: `loops` ve `rooms` çıplak plan yerine `plan_of` ya da `lifted` sorar, `games/games.cpp` jam'lerin oyunlarını oyun limitine saymaz ve oyunu doğrudan bir yere açar, `network/homes.cpp` `games.extra_limits` alanını node'lara taşır ve node'da yaşayan bir oyunun ayarlarına jam'leri ekler, ön kayıt açıkken `auth/routes.cpp` `lets_in` sorar.

## Veri akışı

```
katılma (kod ya da itch.io listesindeki bir oyun)
   -> jam_members: boş bir yer, hesabın içinde olduğu her jam için bir tane
POST /api/games {jam} ya da POST /api/jams/game {gameId, slug} -> jam_members.game_id
   -> settle(user): games.extra_limits = o jam'in limitleri + bittiği saniye
        -> account_revision + 1 -> enforce_game_limit, loops::apply_plan, homes::push_user -> node'larda aynı sütun
odalar ve loop'lar -> plan_of(game) -> lifted(plan, extra_limits): her limitin yüksek olanı, bitişten sonra hiçbiri
run(): her dakika ve adminin değişikliğinden hemen sonra -> settle(limiti farklı olan her oyun) -> bitişe 30, 7 ya da 1 gün kala mail
       node'da: end_here(jam'i biten oyunlar) -> loops::apply_plan -> ek limit kalmaz
```

```
GET /api/itch/start -> çerez (state, verifier, hesap, jam) -> itch.io -> GET /api/itch/callback
   -> kod ve verifier ile token -> kim olduğu -> itch_accounts. Token saklanmaz
```

## Durum

- PostgreSQL: `users.jams_unsettled`, `jams`, her yerdeki oyunla `jam_members`, `itch_accounts`, `games.extra_limits`, `site_settings.itch_client_id`. Node'da sadece `games.extra_limits` vardır.
- Bellek: gönderilen oyunların listeleri, iki dakika; itch.io cevap vermezken bir saat daha.

## Thread'ler ve kilitler

- `run`'ın her sunucuda kendi thread'i vardır ve sadece main'de iş yapar.
- Bir itch.io listesini tek istek okur, mutex'i tutmadan. O sırada soran diğerleri önceki listeyi alır ya da şu an söylenemediğini duyar: kimse istek thread'inde itch.io'yu beklemez. Başarısız bir istekten sonra 30 saniye kimse sormaz.
- Hesap, jam'in satırı tutularak katılır, son kişilik yeri isteyen iki kişi sırayla gelir.
- Bir yerde hangi oyunun durduğu, hesabın satırı tutularak değişir; oyun limiti de aynı satırı tutar. İki istek bir yeri iki kez dolduramaz, planda bir oyun fazla bırakamaz. `jam_members_game` bir oyunu en çok bir yerde tutar.

## Hata ve toparlanma

- `settle` karşılaştırır ve sadece farklı olanı yazar, bu yüzden her an ve yeniden çalışabilir. Hesap hesap ilerler, hata veren biri diğerlerini limitlerinden etmez. Limitler ve oyun sınırının kilitleri tek transaction'dır ve `users.jams_unsettled` işaretini koyar: işaret loop'lar, bağlantılar ve diğer sunucular uyduktan sonra kalkar, arada durmak bir şey kaybettirmez. Ortada olmayan bir node hesabı sonraki teslimatta alır. Bir node limitleri aldığını söyler, eski sürümdeki söylemez ve güncellenene kadar hesabı yeniden alır.
- Main'i ortada olmayan bir node limitleri kendisi bitirir: bitiş yanlarında yazar. Yeni loop ve odalar hemen planı alır, çalışan loop'lar bir dakika içinde uyar.
- Bittikten sonra oyun yeniden plana sayılır. Orada yer yoksa limitin üstündeki her oyun gibi kilitlenir: sahibinin seçtikleri ve en eskiler açık kalır, hiçbir şey silinmez.
- itch.io bazı sunucuları, çoğunlukla veri merkezindekileri, 403 ile sayfalarından uzak tutar. Programlar için olan, giriş yapılan kısım açık kalır. Admin o zaman jam'i elle yazar ve adresini bırakır: `itch_jam_id` 0 olur, katılanlar yine orada giriş yapar ve içeri sadece kodla girilir (`byGame` false). Sayfayı okuyabilen sonraki kayıt numarayı bulur.
- itch.io cevap vermezse kod yine çalışır, kodsuz katılma bunu söyler ve itch.io'dan yeni jam eklenemez.

## Güvenlik sınırları

- Bir jam'in kodu sadece admine giden cevaplardadır. Sabit zamanlı karşılaştırılır, bir hesabın dakikada on denemesi vardır.
- itch.io ile giriş PKCE ve state kullanır, sadece başlatan tarayıcı ve hesap bitirir. Yalnız `profile:me` ister.
- Bir itch.io hesabı burada tek hesaba aittir ve bir jam'e bir kez katılır, sonradan başka hesaba bağlansa bile.
- itch.io'ya bir adresten sadece jam'in adı gider, adminin yazdığı adres asla. Yönlendirmeler izlenmez, cevapların boyu sınırlıdır.
- Girişten sonra sadece adı ve kodu temiz bir jam yoluna gidilir.
- Ön kayıt açıkken, hâlâ yeri olan bir jam'in kodu hemen hesap açar. `jams.let_in` bunları sayar, en çok jam'in yeri kadar. Yeni kod baştan sayar, admin linkin dolduğunu görür.
- Logo en çok 400 KB'lık bir PNG, JPEG ya da WebP'dir, türü baytlarından anlaşılır. `nosniff` ve içinde hiçbir şeyin çalışmasına izin vermeyen bir politikayla yollanır.
- Bir sahnenin sadece adı tutulur: harf, rakam ve tire. Resimler web uygulamasının dosyalarıdır.
- Admin route'ları başka herkese 404 verir.

## Testler

`backend/tests/e2e/jams.py`, kendi itch.io'su ile: `test_jams`, `test_jam_places`, `test_jam_sign_up`, `test_jam_nodes`.

## Nasıl eklenir veya değiştirilir

- **Yeni limit:** yeni bir migration'da sütun, `settle`, `lifted`, `routes.cpp` içinde `limits_of` ve `save`'in denetimleri, bir de `frontend/src/lib/jams.ts` içinde `JamLimits`. Limiti uygulayan kod `plan_of` sormalıdır.
- **Jam'leri olan başka bir site:** `itch.cpp`'nin yanına bir dosya ve `join` içinde bir yol.
