# jams: mimari

Sembol sembol belgeler: [guide/tr/backend-jams/part-1.md](../../../guide/tr/backend-jams/part-1.md). Dizin: [README](../../../guide/tr/backend-jams/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Nedir

Bu sunucunun desteklediği game jam'ler. Admin main'de bir jam oluşturur, katılımcı panelden katılır ve jam bitene kadar bir oyunluk fazladan yer alır. O yerdeki oyun jam'in limitlerini alır. Hesabın planı ve diğer bütün oyunları olduğu gibi kalır, hiçbir şey satılmaz.

## Parçalar

- `jams.cpp`: bir oyunun jam'inin eklediğiyle plan (`lifted`, `plan_of`), yerler (`opened_by`, `enter`, `place_of`, `put`), kodlar, `settle` (her oyunun ne aldığını yazar), `run` (main'de: jam'leri bitirir, bitişten önce mail atar, hediyeleri dağıtır; node'da: `end_here`).
- `gifts.cpp`: adminin bir jam'in katılımcılarına verdiği, birkaç aylık plan ya da bakiye: route'ları ve dağıtan `work`.
- `itch.cpp`: itch.io'daki bir jam'in sayfasını okur, admin adı ve bitişi elle yazmasın diye.
- `routes.cpp`: herkese açık sayfanın, hesapların ve adminin route'ları, bir de panelin bir hesap (`standing_of`) ve bir oyun (`choice_of`) hakkında duyduğu.

Dışarısı: `loops` ve `rooms` çıplak plan yerine `plan_of` ya da `lifted` sorar, `games/games.cpp` jam'lerin oyunlarını oyun limitine saymaz ve oyunu doğrudan bir yere açar, `network/homes.cpp` `games.extra_limits` alanını node'lara taşır ve node'da yaşayan bir oyunun ayarlarına jam'leri ekler, `auth/routes.cpp` kodla kayıt olanı hemen jam'e koyar (`opened_by`, `enter`), planları ve bakiyeyi `billing` verir (`give_plan`, `give_balance`).

## Veri akışı

```
katılma (jam'in kodu) ya da linkle kayıt: hesap ve yeri tek transaction'da
   -> enter: jam_members, boş bir yer, hesabın içinde olduğu her jam için bir tane
POST /api/games {jam} ya da POST /api/jams/game {gameId, slug} -> jam_members.game_id
   -> settle(user): games.extra_limits = o jam'in limitleri + bittiği saniye
        -> account_revision + 1 -> enforce_game_limit, loops::apply_plan, homes::push_user -> node'larda aynı sütun
odalar ve loop'lar -> plan_of(game) -> lifted(plan, extra_limits): her limitin yüksek olanı, bitişten sonra hiçbiri
run(): her dakika ve adminin değişikliğinden hemen sonra -> settle(limiti farklı olan her oyun) -> bitişe 30, 7 ya da 1 gün kala mail -> gifts::work
       node'da: end_here(jam'i biten oyunlar) -> loops::apply_plan -> ek limit kalmaz
POST /api/admin/jams/gift -> jam_gifts, istekte başka bir şey olmaz
gifts::work: zamanı gelen her hediyeden 50 kişi, sonra sıra yine limitlerde
   -> billing::give_plan / give_balance, kaynak jam:<hediye>:<hesap>, her biri için bir kez
   -> jam_gift_people (ne olduğu) ve jam_gift maili, tek transaction
   -> kimse kalmayınca done_at
```

## Durum

- PostgreSQL: `users.jams_unsettled`, `jams`, her yerdeki oyunla `jam_members`, `jam_gifts`, `jam_gift_people`, `games.extra_limits`. Node'da sadece `games.extra_limits` vardır.

## Thread'ler ve kilitler

- `run`'ın her sunucuda kendi thread'i vardır ve sadece main'de iş yapar.
- Hesap, jam'in satırı tutularak katılır, son kişilik yeri isteyen iki kişi sırayla gelir. Kodla kayıt bu satırı, yerlere bakıldığı andan hesap ve yeri yazılana kadar tutar.
- Hediyeler `run`'ın thread'inde dağıtılır, asla bir istekte değil. Bir hediye `begun_at` yazılana kadar iptal edilebilir, ikisinden hangisinin önce geldiğine tek bir ifade karar verir.
- Bir yerde hangi oyunun durduğu, hesabın satırı tutularak değişir; oyun limiti de aynı satırı tutar. İki istek bir yeri iki kez dolduramaz, planda bir oyun fazla bırakamaz. `jam_members_game` bir oyunu en çok bir yerde tutar.

## Hata ve toparlanma

- `settle` karşılaştırır ve sadece farklı olanı yazar, bu yüzden her an ve yeniden çalışabilir. Hesap hesap ilerler, hata veren biri diğerlerini limitlerinden etmez. Limitler ve oyun sınırının kilitleri tek transaction'dır ve `users.jams_unsettled` işaretini koyar: işaret loop'lar, bağlantılar ve diğer sunucular uyduktan sonra kalkar, arada durmak bir şey kaybettirmez. Ortada olmayan bir node hesabı sonraki teslimatta alır. Bir node limitleri aldığını söyler, eski sürümdeki söylemez ve güncellenene kadar hesabı yeniden alır.
- Main'i ortada olmayan bir node limitleri kendisi bitirir: bitiş yanlarında yazar. Yeni loop ve odalar hemen planı alır, çalışan loop'lar bir dakika içinde uyar.
- Bittikten sonra oyun yeniden plana sayılır. Orada yer yoksa limitin üstündeki her oyun gibi kilitlenir: sahibinin seçtikleri ve en eskiler açık kalır, hiçbir şey silinmez.
- Bir hediye bir kez verilir, sunucu ortasında dursa da. `plan_gifts.source` ve `balance_entries.source` hediyeyi ve hesabı söyler ve benzersizdir: sonraki tur billing'e yeniden sorar, zaten verildiğini duyar ve kalanını yazar. Mail, sonuçla aynı transaction'da veritabanında sıraya girer.
- Hediyesi verilemeyen biri başka kimseyi bekletmez. Birer dakika arayla beş kez denenir, sonra listede verilemedi diye durur ve hediye biter.
- Bakiye hediyesi ödemeler kapalıyken bekler: bakiye, çalışan ortama aittir.
- itch.io bazı sunucuları, çoğunlukla veri merkezindekileri, 403 ile sayfalarından uzak tutar. Admin o zaman jam'i elle yazar ve adresini bırakır. Bir jam'i kaydetmek de katılmak da itch.io'ya hiç sormaz, ikisi de onu beklemez.

## Güvenlik sınırları

- Bir jam'in kodu sadece admine giden cevaplardadır. Sabit zamanlı karşılaştırılır, bir hesabın dakikada on denemesi vardır.
- itch.io'ya bir adresten sadece jam'in adı gider, adminin yazdığı adres asla. Yönlendirmeler izlenmez, cevapların boyu sınırlıdır.
- Girişten sonra sadece adı ve kodu temiz bir jam yoluna gidilir.
- Ön kayıt açıkken bir jam'in kodu, jam'de boş yer oldukça hesap açar ve hesap o yeri hemen alır. Yani en çok yer sayısı kadar hesap açar, aynı anda çok kişi gelse de.
- Bir hediyenin her alanı denetlenir: Solo'nun üstünde bir plan ve 1 ile 24 arası ay, ya da 1 ile 1000 arası dolar. Aynı hediye bir dakika içinde ikinci kez kabul edilmez, kaybolan bir cevap kimseye iki kez verdirmez. Yasaklı hesaplar ve jam'den çıkarılanlar bir şey almaz.
- Logo en çok 400 KB'lık bir PNG, JPEG ya da WebP'dir, türü baytlarından anlaşılır. `nosniff` ve içinde hiçbir şeyin çalışmasına izin vermeyen bir politikayla yollanır.
- Bir sahnenin sadece adı tutulur: harf, rakam ve tire. Resimler web uygulamasının dosyalarıdır.
- Admin route'ları başka herkese 404 verir.

## Testler

`backend/tests/e2e/jams.py`, kendi itch.io'su ile: `test_jams`, `test_jam_places`, `test_jam_sign_up`, `test_jam_gifts`, `test_jam_nodes`.

## Nasıl eklenir veya değiştirilir

- **Yeni limit:** yeni bir migration'da sütun, `settle`, `lifted`, `routes.cpp` içinde `limits_of` ve `save`'in denetimleri, bir de `frontend/src/lib/jams.ts` içinde `JamLimits`. Limiti uygulayan kod `plan_of` sormalıdır.
- **Yeni bir hediye türü:** `jam_gifts` içinde sütun, `gifts.cpp` içinde `add`'in denetimi ve `give`'in bir dalı, onu bir kaynak için bir kez veren fonksiyon, `jam_gift` maili, bir de adminde `jam-give.tsx` ve `jam-gifts.tsx`.
