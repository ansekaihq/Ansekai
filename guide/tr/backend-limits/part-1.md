# backend-limits — bölüm 1: istek sınırlayıcı (rate limiter) ve IP izin/engel listeleri

## Bu bölüm nedir

Ansekai bir oyun arka ucudur (game backend). Oyun geliştiricileri oyunları için "modül" açar (modül, bir oyunun oyuncular, odalar veya depolama gibi tek bir özelliğidir). Her modülün bir "politikası" (policy) olabilir: bir istemcinin kaç istek yapabileceği ve hangi IP adreslerinin modülü kullanabileceği. Bu bölüm, böyle bir politikayı okuyan ve uygulayan koddur. İki dosyadan oluşur: `limits.hpp` başlığı ve `limits.cpp`. İkisi de `ansekai::limits` isim alanındadır (namespace).

Beş iş vardır:
1. Bir politikayı JSON'dan okumak ve her sayıyı denetlemek (`parse_policy`).
2. Bir IP adresinin `10.0.0.0/8` gibi bir ağın içinde olup olmadığına bakmak (`network_contains`, `valid_network`).
3. Bir adresin modüle hiç erişip erişemeyeceğine karar vermek (`address_allowed`).
4. İstekleri saymak ve "devam" ya da "çok fazla" demek (`Limiter::check`).
5. Hesapların yanlış şifrelerini ve kodlarını saymak (`Guesses`).

Limiter yalnızca bellekte yaşar. Veritabanına ya da diske hiçbir şey yazılmaz. Birçok iş parçacığından (thread) çağrılması güvenlidir. Bir denetimin sonucu bir `Verdict`'tir: status 0 devam et demektir, aksi halde bir HTTP durumu (403 veya 429), kısa bir hata kodu ve saniye cinsinden yeniden deneme süresi (retry-after) döner.

## Baştan sona nasıl çalışır

```
game owner saves limits JSON (games/routes.cpp)
        |  parse_policy(json) must succeed, else 400 invalid_limits
        v
   stored as text in the module row of the database
        |
player request (players/routes.cpp)
        |  parse_policy(json::parse(access.limits))
        v
 Limiter::check(owner, policy, ip)
   1. address_allowed?  no -> 403 ip_blocked
   2. source = counted_source(ip)   (IPv6 -> its /64)
   3. for each rule:
        key = owner|source-or-*|window|max|block
        check_rule(key, rule)  -> locks one of 16 shards
   4. return the verdict with the longest retry_after
```

`check_rule` içinde sayaç, iki sabit zaman kovasından (bucket) oluşan kayan bir pencere (sliding window) kullanır: mevcut kova ve önceki kova. Sayım şudur: `previous * (1 - mevcut kovada ne kadar ilerlendiği) + current`. Bu sayıya bu istek de eklenince `max_requests` aşılırsa istek reddedilir. Kuralda `block_seconds > 0` ise anahtar ayrıca o süre boyunca engellenir.

Diğer çağıranlar aynı sınıfı sabit yazılmış politikalarla kullanır: `auth/routes.cpp` içindeki kayıt sınırı (`too_many_sign_ups`), `site/site.cpp` içindeki site geneli sınır (`limited`), `mcp/mcp.cpp` içinde bir adresin `/mcp/docs` çağrıları (`handle_docs`), `players/routes.cpp` içindeki e-posta denetimi sınırı ve bir adresin bir oyundaki yanlış şifreleri. Her biri kendi `static` `Limiter` nesnesini tutar.

Yanlış şifreler `Guesses` üzerinden geçer: panel (`auth/routes.cpp`), adminin ikinci adımı (`auth/second_factor.cpp`) ve oyuncular (`players/routes.cpp`) birer `static` nesne tutar.

## Dosyalar

### `Ansekai/backend/include/ansekai/limits/limits.hpp` — herkese açık tipler ve fonksiyon bildirimleri

Başlık yalnızca ihtiyacı olanı içerir (include). nlohmann json'u önceden bildirir (forward-declare, `json_fwd.hpp`); böylece başlığı kullananlar tüm JSON kütüphanesini çekmez.

#### `using Clock = std::chrono::steady_clock`
Bu modülde her yerde kullanılan saat. Sabit saat (steady clock) hiç geriye gitmez, bu yüzden sistem tarihinin değişmesi sayaçları bozamaz. Çağıranlar kendi `now` değerlerini verebilir (testler zamanı taklit etmek için bunu yapar).

#### `enum class Scope { SameIp, AnyIp }`
Bir kuralın kimi saydığı. `SameIp`: her adresin kendi sayacı vardır. `AnyIp`: tüm adresler tek bir sayacı paylaşır. JSON'da bunlar `"ip"` ve `"any"` olarak yazılır.

#### `struct Rule`
Alanlar: `scope`, `window_seconds`, `max_requests`, `block_seconds`. Anlamı: `window_seconds` içinde `max_requests` değerinden fazla istek, `block_seconds` kadar engellenir. `block_seconds` sıfırsa istemci yalnızca sayı düşene kadar reddedilir (ek engel yok). `parse_policy` (doldurur) ve `Limiter::check` (okur) tarafından kullanılır. Başka modüller de `Rule` nesnelerini bu alan sırasıyla süslü parantez ilklendirmesiyle (brace initialization) elle kurar.

#### `struct Policy`
Alanlar: `rules` (Rule listesi), `allow` (ağ metinleri listesi), `block` (ağ metinleri listesi). Boş bir `allow`, her adrese izin var demektir. Varsayılan `Policy{}` "kural yok, herkese izin var" anlamına gelir, yani hiçbir şeyi sınırlamaz. `players/routes.cpp`, saklanan JSON geçerli olmadığında bu varsayılanı kullanır.

#### `struct Verdict`
Alanlar: `status` (int, 0 = istek devam edebilir), `code` (`"rate_limited"` veya `"ip_blocked"` gibi bir `const char*`, varsayılan boş metin), `retry_after` (saniye, varsayılan 0). `code` metin sabitlerini (string literal) gösterir, bu yüzden asla boşta kalmaz (dangling olmaz).

#### `std::optional<Policy> parse_policy(const nlohmann::json &value)`
Burada bildirilir, `limits.cpp` içinde tanımlanır. Herhangi bir şey aralığın dışındaysa boş bir optional döner.

#### `bool network_contains(std::string_view network, std::string_view ip)`
Adres ağın içinde mi. Ağ CIDR olabilir (`10.0.0.0/8`, `2001:db8::/32`) ya da tek bir adres olabilir.

#### `bool valid_network(std::string_view network)`
Metin geçerli bir ağ mı.

#### `bool address_allowed(const Policy &policy, std::string_view ip)`
Adresin bir modüle erişmesine izin var mı (önce engel listesi, sonra izin listesi).

#### `class Limiter`
Tüm oyunların isteklerini sayar. Tüm iş parçacıkları için güvenlidir. Herkese açık kısım: `Limiter()` kurucusu (constructor), `check(...)` ve `give_back(...)`. Özel kısım: `Counter` yapısı, `Shard` yapısı, `check_rule` ve `shard_of` metotları, `seed_` metni ve 16 `Shard`'lık bir dizi.

- `Counter` şunları tutar: `bucket` (sayacın hangi zaman kovası numarasında olduğu), `current` (bu kovadaki istekler), `previous` (önceki kovadaki istekler), `blocked_until` (anahtarın hangi zamana kadar engelli olduğu), `last_seen` (en son ne zaman dokunulduğu, temizlik için kullanılır).
- `Shard` bir mutex ve bir `unordered_map<string, Counter>` tutar. Parçalamak (sharding), tek kilit yerine 16 kilit demektir; böylece iş parçacıkları birbirini nadiren bekler.
- `seed_` her limiter için rastgeledir; böylece kimse hepsi aynı parçaya (shard) düşecek anahtarlar seçemez.

`Limiter` içinde bir mutex bulunur, bu yüzden kopyalanamaz ya da taşınamaz. Çağıranlar onu bu nedenle `static` yerel değişken ya da üye olarak tutar.

#### `class Guesses`
Hesapların yanlış şifreleri. Kurucusu `Guesses(window_seconds, from_one, from_all, few)`, metotları `take` ve `give_back`. Özel kısım: bir `Limiter` ve üç `Policy` nesnesi, `one_`, `all_` ve `few_`. Deneme şifre kontrol edilmeden önce alınır, yani aynı anda gönderilen denemelerin her biri sayılır; doğru olan geri verilir. Bir adres kendi yanlış denemelerinden sonra bekler. Bir hesap her yerden çok sayıda yanlış aldığında her adresin yalnızca birkaç denemesi olur: çok adresten tahmin etmek yavaşlar, hesabın sahibinin kendi adresindeki denemeleri ise durur, kimse onu dışarıda bırakamaz.

#### `struct Guesses::Try`
`take`'in döndürdüğü ve `give_back`'in istediği şey: `wait` (bu adresin bir sonraki denemeden önce beklediği saniye, hemen deneyebiliyorsa 0) ve `few` (deneme, hesap çok yanlış aldıktan sonra her adrese kalan birkaç denemeden mi geldi).

#### `std::string source_of(std::string_view ip)`
Bir adresin sayımının kime ait olduğu: bir IPv4 adresi kendisidir, bir IPv6 hattının bütün bir /64'ü vardır. Diğer modüller, bir policy kuralı olmayan şeyleri bununla sayar: bağlantıları, oturumları ve şeritleri.

#### `std::string line_of(std::string_view ip)`
Bir adresin ait olduğu hat; tek bir sayımın kapsadığından daha geniştir: sağlayıcı bir IPv6 müşterisine bir /48'e kadar yer verir, bu da her biri ayrı sayılan 65536 tane /64 demektir.

### `Ansekai/backend/src/limits/limits.cpp` — gerçekleştirme

Dosya `using` satırları ve sabitlerle başlar. Sonra özel yardımcıların bulunduğu isimsiz bir isim alanı (anonymous namespace), ardından herkese açık fonksiyonlar, sonra `counter_key` ve `make_room` içeren bir başka isimsiz isim alanı, en sonda `Limiter` ve `Guesses` metotları ile `line_of` gelir.

#### Sabitler (dosya düzeyinde)
- `kMaxRules` = 10: bir politikadaki en fazla kural sayısı.
- `kMaxNetworks` = 100: `allow` içindeki ve ayrıca `block` içindeki en fazla girdi.
- `kMaxWindow` = saniye cinsinden 7 gün.
- `kMaxBlock` = saniye cinsinden 30 gün.
- `kMaxRequests` = 1.000.000.
- `kMaxCounters` = 200.000: bir parçadaki en fazla sayaç. Çok sayıda adresi olan bir saldırganın belleği doldurmasını engeller.
- `kMadeRoom` = `kMaxCounters / 8`: dolu bir parçanın bir seferde attığı sayaç sayısı.
- `kCounterLife` = 1 saat: bir saattir görülmeyen sayaç, parça dolduğunda silinebilir.

#### `struct Address` (özel)
`family` (`AF_INET` veya `AF_INET6`) ve 16 `bytes` tutar. IPv4 ilk 4 baytı kullanır.

#### `parse_address(std::string_view text)` (özel)
Metni `inet_pton` ile bir `Address`'e çevirir. Önce IPv4'ü, sonra IPv6'yı dener. İkisi de olmazsa `nullopt` döner. Özel durum: `::ffff:a.b.c.d` biçimindeki bir IPv6 adresi (çift yığınlı (dual-stack) bir soketteki IPv4 istemci), son 4 bayt öne taşınıp family `AF_INET` yapılarak düz bir IPv4 adresine çevrilir. Böylece `1.2.3.0/24`, `::ffff:1.2.3.9` ile eşleşir. `inet_pton` sonu null olan bir metin istediği için metni bir `std::string`'e kopyalar. `counted_source`, `parse_network`, `network_contains` tarafından çağrılır.

#### `counted_source(std::string_view ip)` (özel)
Bir sayacın ait olduğu metni verir. Geçerli bir IP değilse metni olduğu gibi döndürür. IPv4: normal metin. IPv6: son 8 bayt sıfırlanır ve `/64` eklenir. Nedeni: bir ev hattına genellikle tam bir /64 verilir, bu yüzden bir bot her denemede adresini değiştirip hiç sayılmayabilirdi. Örnek: `2001:db8:1:2:aaaa::5`, `2001:db8:1:2::/64` olur. `Limiter::check`, `Limiter::give_back` ve `source_of` tarafından çağrılır.

#### `struct Network` (özel)
Bir `Address` ile bit cinsinden bir `prefix` uzunluğu.

#### `parse_network(std::string_view text)` (özel)
`/` işaretinden böler. Sol taraf geçerli bir adres olmalıdır. Eğik çizgi yoksa tek bir adres demektir (prefix 32 veya 128). Sağ taraf `from_chars` ile okunur; boş olmamalı, tamamen sayısal olmalı ve 0 ile 32 (IPv4) veya 128 (IPv6) arasında olmalıdır. Aksi halde `nullopt`. Not: `::ffff:1.2.3.0/120` gibi IPv4'e eşlenmiş (IPv4-mapped) bir IPv6 ağı `parse_address` tarafından IPv4'e çevrilir, ama prefix bu durumda 32'ye karşı denetlenir (belirsiz: eşlenmiş ağlarda uzun prefix için bunun istenip istenmediği; 32'nin üstündeki böyle bir prefix basitçe reddedilir).

#### `same_prefix(const Address &first, const Address &second, int prefix)` (özel)
İlk `prefix` biti karşılaştırır. Tam baytları `memcmp` ile, artan bitleri bir maskeyle karşılaştırır. Prefix 0 her şeyle eşleşir. Adres ailelerini (family) denetlemez; bunu çağıran yapar.

#### `read_number(const json &rule, const char *name, int low, int high, int &out)` (özel)
Bir kural nesnesinden tek bir tamsayı alanı okur. Alan yoksa, tamsayı değilse (`5.5` gibi ondalık sayı başarısız olur) ya da `low..high` dışındaysa başarısız olur (false döner). Başarılıysa `out` içine yazar.

#### `read_networks(const json &value, const char *name, std::vector<std::string> &out)` (özel)
`allow` ya da `block` listesini okur. Alanın olmaması sorun değildir (true). Var ama dizi değilse ya da `kMaxNetworks` değerinden uzunsa başarısız olur. Her öğe bir metin olmalı ve `valid_network` denetiminden geçmelidir. Geçerli öğeler `out` içine eklenir.

#### `seconds_until(Clock::time_point now, Clock::time_point moment)` (özel)
`now` ile `moment` arasındaki saniye, yukarı yuvarlanarak tam sayıya çevrilir. Etkin bir engelin yeniden deneme süresi için kullanılır.

#### `parse_policy(const json &value)` (herkese açık)
Girdi bir JSON nesnesi olmalıdır, değilse `nullopt`. İsteğe bağlı `rules`: en fazla 10 nesneden oluşan bir dizi olmalıdır. Her kuralda şunlar gerekir:
- `scope`: `"ip"` ya da `"any"` metni.
- `windowSeconds`: 1 ile `kMaxWindow` arasında tamsayı.
- `maxRequests`: 1 ile `kMaxRequests` arasında tamsayı.
- `blockSeconds`: 0 ile `kMaxBlock` arasında tamsayı.
Sonra isteğe bağlı `allow` ve `block` ağ dizileri gelir. Herhangi bir sorun `nullopt` döndürür (çağıran 400 `invalid_limits` gönderir). Boş nesne `{}` hiçbir şeyi sınırlamayan geçerli bir politikadır. Bilinmeyen fazladan alanlar yok sayılır. Çağıranlar: `games/routes.cpp` (sahibi sınırları kaydederken, yalnızca doğrular) ve `players/routes.cpp` (her istekte, saklanan metni ayrıştırır).

Küçük örnek:
```json
{"rules":[{"scope":"ip","windowSeconds":60,"maxRequests":30,"blockSeconds":300}],
 "allow":["10.0.0.0/8"], "block":["10.1.2.3"]}
```
Bir adres dakikada 30 istek gönderebilir; 31. istek onu 5 dakika engeller. Yalnızca 10.x.x.x adresleri gelebilir, 10.1.2.3 hariç.

#### `valid_network(std::string_view network)` (herkese açık)
`parse_network` başarılı olursa true. `read_networks` tarafından kullanılır.

#### `network_contains(std::string_view network, std::string_view ip)` (herkese açık)
İkisini de ayrıştırır. Yalnızca ikisi de ayrışırsa, aynı aileye aitse ve `same_prefix` true ise true döner. Bir IPv4 ağı hiçbir IPv6 adresiyle eşleşmez (eşlenmiş olanlar hariç, onlar IPv4 olmuştu). Çöp girdi false verir. Bu yüzden `block` içindeki kötü bir ağın kimseyi engellemediğine dikkat edin; ancak `parse_policy` kötü ağları reddeder, dolayısıyla böyle bir şey kaydedilemez.

#### `address_allowed(const Policy &policy, std::string_view ip)` (herkese açık)
Engel listesi kazanır: `block` içindeki herhangi bir eşleşme false döndürür. Sonra `allow` boşsa true; değilse yalnızca bir `allow` girdisi eşleşirse true. Yan etki: yok. Sınır durumu: `allow` listesi boş değilse ayrıştırılamayan bir IP'ye izin verilmez; `allow` listesi boşsa ve engel eşleşmesi yoksa ayrıştırılamayan bir IP bile geçer.

#### `counter_key(std::string_view owner, const Rule &rule, std::string_view source)` (özel)
Bir sayacın durduğu anahtar: `owner|source-veya-*|window|max|block`, `AnyIp` kuralı için `*`. `Limiter::check` ve `Limiter::give_back` onu aynı şekilde kurar.

#### `make_room(Counters &counters, Clock::time_point now)` (özel şablon, template)
Eski sayaçlar silindikten sonra bir parça hâlâ doluysa çağrılır. Her sayaç için (engelli mi, last_seen) listesi kurar, en küçük `kMadeRoom` girdiyi bulmak için `nth_element` kullanır ve onları siler. Sıralama: engelli olmayanlar engellilerden önce gelir (false < true), sonra en eski `last_seen` önce. Yani engelli olmayanlar ve en eskiler önce gider, engelliler en sona kalır. Nedeni: yeni adreslerden oluşan bir sel, tahmin yürütmeye çalışan ve şu an engelli olan birinin sayısını silmemelidir. Maliyet: parça kilidi tutulurken dolu bir parçada O(n).

#### `Limiter::Limiter()`
`seed_` alanını 16 rastgele baytla doldurur (`std::random_device` değerinden 4 kez). Parça seçiminde tuz (salt) olarak kullanılır.

#### `Limiter::shard_of(const std::string &key)` (özel)
Bir anahtarın durduğu parça: `seed_ + key` hash değerinin 16'ya göre modülü.

#### `Limiter::check_rule(const std::string &key, const Rule &rule, Clock::time_point now)` (özel)
Bir anahtar için bir kurala karşı bir isteği sayar. Adımlar:
1. Parçayı `shard_of` ile seç. Mutex'ini kilitle.
2. Parça `kMaxCounters` veya daha fazla sayaç tutuyorsa: `kCounterLife` süresinden uzun zamandır görülmeyen sayaçları sil; hâlâ doluysa `make_room` çağır. Sessiz bir sunucu hiç temizlik yapmaz.
3. Sayacı bul ya da oluştur, `last_seen = now` yap. (Oluşturma, sonradan reddedilen bir istek için bile yapılır.)
4. `blocked_until > now` ise: kalan saniyelerle 429 `rate_limited` döndür.
5. Kova numarasını `floor(saat_başlangıcından_beri_saniye / window)` olarak ve kovanın içinde ne kadar ilerlendiğini (`into_bucket`, 0 ile 1 arası) hesapla. Kova değiştiyse: `previous`, yeni kova tam olarak bir sonraki kovaysa eski `current` olur, değilse 0; `current` 0 olur.
6. `seen = previous * (1 - into_bucket) + current`. `seen + 1 > max_requests` ise: `block_seconds > 0` ise `blocked_until` ayarlanır ve `retry_after = block_seconds` ile 429 döner; değilse kovada kalan süreye eşit, en az 1 olan retry_after ile 429 döner.
7. Aksi halde `current += 1` ve boş Verdict (status 0) döner.
Reddedilen istekler sayılmaz. Not: kova, sabit saatin `now.time_since_epoch()` değerine dayanır (Linux'ta açılıştan beri geçen süre), bu yüzden kova kenarları her anahtar için aynıdır.

#### `Limiter::check(std::string_view owner, const Policy &policy, std::string_view ip, Clock::time_point now)`
Herkese açık giriş noktası. `owner`, hangi oyunun hangi modülü olduğunu söyler (örneğin `gameId|module`, `gameId|email`, `signup`, `site` ya da `site:auth`). Adımlar: `address_allowed` false ise saymadan `{403, "ip_blocked", 0}` döndür. Aksi halde `counted_source(ip)` hesapla. Her kural için anahtarı `counter_key` ile kur ve `check_rule` çağır. Önceki bir kural reddetmiş olsa bile her kural her zaman denetlenir ve sayılır. Dönen karar, en büyük `retry_after` değerine sahip reddedilen karardır (sonraki biri yalnızca kesin olarak daha büyükse kazanır). Kural yoksa status 0. Varsayılan `now`, `Clock::now()` değeridir.
Anahtar window, max ve block değerlerini içerdiği için politikadaki bir kuralı değiştirmek yeni bir sayaç başlatır; eski sayaçlar temizlikle ölür.
Çağıranlar: `players/routes.cpp` (modül kapısı, e-posta denetimi ve bir adresin yanlış şifreleri için `login`), `auth/routes.cpp` (`too_many_sign_ups`), `site/site.cpp` (`limited`), `mcp/mcp.cpp` (`handle_docs`), `worlds/routes.cpp` (`keep_upload`), `billing/billing.cpp` (`may_call`), `Guesses::take`.

#### `Limiter::give_back(std::string_view owner, const Policy &policy, std::string_view ip, Clock::time_point now)`
`check`'in saydığı ama sayılmaması gerektiği anlaşılan bir isteği geri alır: her kural için sayacı parçasının kilidi altında bulur ve `current` değerini bir azaltır. Bir önceki kovada sayılmış istek kalır, kendiliğinden biter. Bir engeli kaldırmaz. Çağıranlar: `Guesses::give_back`, `players/routes.cpp` (`login`).

#### `Guesses::Guesses(int window_seconds, int from_one, int from_all, int few)`
Üç politikayı doldurur: `one_` adres başına `from_one` deneme ve ardından bir pencere kadar bekleme, `all_` tüm adresler için birlikte `from_all` deneme, engel yok, `few_` adres başına `few` deneme ve yine bir pencere kadar bekleme.

#### `Guesses::take(std::string_view account, std::string_view ip, Clock::time_point now)`
Bir deneme alır. Önce `one_`: reddederse `wait` onun `retry_after` değeridir. Sonra `all_`: hesapta yer varken deneme serbesttir. Yer kalmadıysa adres `few_`'dan harcar ve `few` true olur. Üçü `one|account`, `all|account` ve `few|account` altında sayılır. Çağıranlar: `auth/routes.cpp` içindeki `too_many_logins`, `auth/second_factor.cpp` içindeki `take_try`, `players/routes.cpp` içindeki `login`.

#### `Guesses::give_back(std::string_view account, std::string_view ip, const Try &taken, Clock::time_point now)`
Şifre doğruydu. Deneme `one_`'a ve hangisinden geldiyse `few_`'a ya da `all_`'a geri döner: hesabın sahibi giriş yaptığında yabancıların yanlışları sayılmış kalır.

#### `source_of(std::string_view ip)` (herkese açık)
Backend'in geri kalanı için `counted_source`. Çağıranlar: `core::Places::take` (`core/places.cpp`), `http/server.cpp` ve `webtransport/server.cpp` içindeki `lane_of`, `link/server.cpp` içindeki `run_message` ve `link/sessions.cpp` içindeki `SessionTable::create`.

#### `line_of(std::string_view ip)` (herkese açık)
IPv4 ya da adres olmayan bir metin: olduğu gibi. IPv6: ilk 48 bit, gerisi sıfırlanır (`2001:db8:1:2::5`, `2001:db8:1::` olur). Çağıran: `auth/routes.cpp` içindeki `too_many_sign_ups`.

Testler `Ansekai/backend/tests/limits_test.cpp` içindedir (bu parçanın dışında).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxRules` | 10 | Politika başına kural |
| `kMaxNetworks` | 100 | `allow` içindeki ve `block` içindeki girdiler |
| `kMaxWindow` | 604800 (7 gün) | En büyük `windowSeconds` |
| `kMaxBlock` | 2592000 (30 gün) | En büyük `blockSeconds` |
| `kMaxRequests` | 1000000 | En büyük `maxRequests` |
| `kMaxCounters` | 200000 | Parça başına sayaç (16 parça, yani en çok toplam 3,2 milyon) |
| `kMadeRoom` | 25000 | Parça doluyken ve eski sayaç yokken atılan sayaçlar |
| `kCounterLife` | 1 saat | Parça doluyken bir sayacın atılacağı yaş |
| parça sayısı | 16 | `Limiter` içindeki `std::array<Shard, 16>` |
| JSON `scope` | `"ip"` / `"any"` | `SameIp` / `AnyIp` |
| JSON `windowSeconds` | 1..604800 | Pencere uzunluğu |
| JSON `maxRequests` | 1..1000000 | Pencerede izin verilen istekler |
| JSON `blockSeconds` | 0..2592000 | Engel uzunluğu; 0, yalnızca sayı düşene kadar reddet demektir |
| Verdict kodları | `rate_limited` (429), `ip_blocked` (403) | İstemcilerin gördüğü |

## Dikkat edilecek noktalar

- Denetimlerin sırası: `address_allowed` ilk çalışır, bu yüzden engelli bir adres 403 alır ve hiç sayılmaz.
- Başka bir kural zaten reddetmiş olsa bile her istekte her kural sayılır. Reddedilen istekler sayıya eklenmez, ama bir engel ayarlanmadıkça hiçbir şeyi uzatmaz.
- IPv6 istemciler `SameIp` kurallarında /64'e göre sayılır. Aynı /64 üzerindeki iki kullanıcı bir sayacı paylaşır. IPv4 tam adresi kullanır.
- İzin/engel ağları tam adres üzerinden eşleşir (orada IPv6 /64'e genişletilmez).
- Temizlik yalnızca bir parça dolduğunda yapılır. O zamana kadar bellek büyür (parça başına `kMaxCounters` ile sınırlı).
- Anahtar, `|` ayraçlarıyla owner metnini içerir. Oyuncular `gameId|module`, yanlış şifreler hesabın önünde `one|`, `all|` ya da `few|` kullanır.
- `Verdict::code` ham bir `const char*`'dır; ona yalnızca metin sabitleri atayın.
- `make_room` parça kilidi altında çalışır ve O(n)'dir; bu tasarım gereği nadirdir.
- `players/routes.cpp`, saklanan JSON, JSON olarak ayrışıp `parse_policy`'de başarısız olursa sessizce boş bir politika (sınırsız) kullanır; sizi koruyan, kaydederken yapılan doğrulamadır. (Orada saklanan metin üzerinde görünür bir koruma olmadan `json::parse` çağırır, bu yüzden hiç JSON olmayan bir metin istisna (exception) fırlatır; belirsiz: çağıranın bunu yakalayıp yakalamadığı.)
- Yeniden deneme süresi duvar saatiyle değil sabit saatle ölçülür; testler sahte bir `now` verir.
- `Guesses` kullanan bir yer, şifre kontrol edilmeden önce `take`, doğru çıkınca aynı `Try` ile `give_back` çağırır; ikinci çağrı olmazsa her giriş yanlış sayılır.
- Her çağıran kendi `Limiter` nesnesine sahiptir, bu yüzden farklı çağıranların sayaçları asla karışmaz ve sayaçlar yeniden başlatmada kaybolur.
- `parse_policy`, `{}` ve `rules: []` değerlerini kabul eder: bunlar "sınır yok" demektir.

## Nasıl değiştirilir

1. Bir kurala yeni alan eklemek (örneğin istek başına maliyet): alanı `limits.hpp` içindeki `Rule`'a ekleyin, `parse_policy` içinde `read_number` ile (yeni bir `k...` sınır sabitiyle) okuyun, `check_rule` içinde kullanın ve değişen değerler eski sayaçları yeniden kullanmasın diye `counter_key` içinde kurulan anahtara ekleyin. `Rule`'u süslü parantez ilklendirmesiyle kuran kodun (`auth/routes.cpp`, `site/site.cpp`, `mcp/mcp.cpp`, `players/routes.cpp`) alan sırasına bağlı olduğunu unutmayın; yeni alanları varsayılan değerle sona ekleyin.
2. Bir sınırı değiştirmek (örneğin 20 kurala izin vermek): `limits.cpp` başındaki `kMaxRules` (ya da ilgili sabit) değerini değiştirin. Sayıyı anan panele ve dokümanlara bakın.
3. Üçüncü bir kapsam türü eklemek (örneğin oyun-kullanıcı başına): `Scope`'a bir değer ekleyin, metnini `parse_policy` içinde kabul edin ve `counter_key` içinde ele alın.
4. Yeni bir rotayı sınırlamak: o rotanın dosyasında bir `static ansekai::limits::Limiter limiter;` tutun, bir `Policy` kurun (`site/site.cpp`'nin yaptığı gibi) ve `limiter.check(owner, policy, ip)` çağırın; `status != 0` ise `verdict.status`, `verdict.code` ve `retryAfter` ile yanıt verin.
5. IPv6'nın gruplanma biçimini değiştirmek: `limits.cpp` içindeki `counted_source` fonksiyonunu düzenleyin (son 8 baytın `/64` sıfırlaması), bütün bir hattın /48'i için `line_of`'u.
6. Yeni bir şeyin yanlış denemelerini saymak: bir `static ansekai::limits::Guesses` tutun, kontrolden önce `take(account, ip)` çağırın, `wait` 0 değilse 429 ile yanıt verin, deneme doğruysa `give_back` çağırın.
