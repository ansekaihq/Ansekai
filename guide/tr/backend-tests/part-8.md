# backend-tests — bölüm 8: http, limits, link, mailler, realtime, rooms, shares, thread pool ve tokens testleri

## Bu bölüm ne işe yarar

Ansekai oyun backend'idir (oyunlara hesap, oda, eklenti, depolama gibi şeyler veren bir C++ sunucusu). `Ansekai/backend/tests` klasörü küçük test programlarını tutar. Bu bölüm bunlardan on beşini anlatır: `cache_test.cpp`, `code_test.cpp`, `crashes_test.cpp`, `docs_search_test.cpp`, `game_mail_test.cpp`, `http_test.cpp`, `limits_test.cpp`, `link_test.cpp`, `mail_pictures_test.cpp`, `members_test.cpp`, `realtime_test.cpp`, `rooms_test.cpp`, `shares_test.cpp`, `thread_pool_test.cpp` ve `tokens_test.cpp`.

Her dosya kendi `main()` fonksiyonu olan ayrı bir programdır. Test çatısı (framework) yoktur (GoogleTest da yok, Catch de). Her dosya aynı `ANSEKAI_CHECK(condition)` makrosunu tanımlar. Koşul yanlışsa stderr'e `file:line: check failed: <koşulun metni>` yazar ve `std::abort()` çağırır. `assert` kullanmaz; bu yüzden release derlemelerinde de çalışır (orada `assert` kapalıdır). Test fonksiyonları isimsiz bir namespace (anonymous namespace) içindedir ve `main()` onları tek tek çağırır. Sıfır olmayan çıkış (abort) testin başarısız olduğu anlamına gelir.

Dosyalar `Ansekai/backend/tests/CMakeLists.txt` içinde `ansekai_add_test(name source)` yardımcı fonksiyonuyla kaydedilir. Bu fonksiyon `ansekai_core` (sunucu kodunu içeren kütüphane) ile bağlanmış bir çalıştırılabilir dosya üretir, `-Wall -Wextra` ile derler ve `add_test` ile kaydeder; böylece `ctest` onu çalıştırır. Hiçbiri veritabanı ya da başka bir makine istemez, `members_test` bu makinede soket açar. (Aynı CMake dosyasındaki `e2e` testi farklıdır: yerel bir PostgreSQL ister. Bu bölümde değildir.)

Burada kullanılan kelimeler. **Tsunagi**, sunucunun altındaki io_uring ağ motorudur. **Room** (oda), oyuncuların durumu paylaştığı canlı bir maçtır. **Plugin** (eklenti), sunucuda çalışan bir Luau betiğidir. **Replica**, bir odanın oyunculara gönderilen durum kopyasıdır. **Lane** (şerit), thread pool içindeki adlandırılmış bir kuyruktur (genelde oyun veya hesap başına bir şerit). **Hub**, gerçek zamanlı olaylar için bellekte çalışan yayınla/abone ol (publish/subscribe) santralidir. **Token**, oyuncunun kim olduğunu kanıtlamak için gösterdiği imzalı bir metindir.

## Baştan sona nasıl çalışır

```
ctest
  |-- cache_test        -> what goes when the cache gets smaller
  |-- code_test         -> code, bodies, steps and values that end in time, a full machine
  |-- crashes_test      -> code the server died with
  |-- docs_search_test  -> sections and anchors of the docs, questions, pieces of text
  |-- game_mail_test    -> addresses, texts, templates and pictures of mails, where a connection may go, names and days of addresses of ours
  |-- http_test         -> HTTP parser, Router, response head, JSON depth
  |-- limits_test       -> rate limiter, IP networks, policy parsing
  |-- link_test         -> messages, answers and shares of the sessions of TCP and UDP
  |-- mail_pictures_test -> QR codes, cut pictures, fonts and pictures from an address
  |-- members_test      -> waits between members that end in time, certificates, headers
  |-- realtime_test     -> path rules, WebSocket frames, Hub
  |-- rooms_test        -> binary wire values, Replica deltas, History (hit checks)
  |-- shares_test       -> time of a game on the threads, the cache of compiled code, ids
  |-- thread_pool_test  -> fair lanes, limits of a lane and of a group
  `-- tokens_test       -> JWT / PASETO issue and check
```

Her program: `main()` test fonksiyonlarını sırayla çalıştırır. İlk başarısız `ANSEKAI_CHECK` programın tamamını abort eder. Hepsi geçerse `cache_test` ve `http_test` `ok`, `code_test` `code tests passed`, `crashes_test` `crashes tests passed`, `docs_search_test` `docs search tests passed`, `game_mail_test` `game mail tests passed`, `mail_pictures_test` `mail pictures tests passed`, `rooms_test` `rooms tests passed`, `shares_test` `shares tests passed`, `members_test` `members tests passed`, `thread_pool_test` `thread pool tests passed`, `link_test` `link tests passed` yazar. Diğerleri bir şey yazmaz ve 0 döndürür.

## Dosyalar

### `Ansekai/backend/tests/cache_test.cpp` — önbellek küçülünce ne gider

`ansekai/cache/cache.hpp`'yi `/tmp` içindeki bir klasörde gerçek bir depo ve 4 MB bellekle test eder. Bir thread `cache::run` çalıştırır, çok sayıda key'in nesnelerini o siler. Veritabanı yoktur: `Owner` elle doldurulur.

#### `owner(account, memory)`, `put(...)`, `there(...)`
Özel yardımcılar: diskte çok yeri ve planının vereceği bellek payı olan bir hesap, şu kadar baytlık bir yazma, ve bir key'in orada olup olmadığı.

#### `shrinks_one_game()`
Bir hesabın, her biri diskte 1200 key'li iki oyunu. `shrink_game` ilkini yarıya indirir: yaklaşık 600 key kalır, ilk yazılmış olsa da az önce okunan bir key durur ve öteki oyunun bütün key'leri yerindedir. Sonra `make_room` istenen kadarını hesabın en eski key'lerinden boşaltır, pek fazlasını değil, ve o kadar yoksa false der.

#### `drops_games_and_players()`
Bir oyunun, hiç kimsenin ve iki oyuncunun 1200 key'i, yarısı bellekte yarısı diskte. `drop_player` bir oyuncunun key'lerini alır ve başka bir oyundaki aynı adlı key'i bırakır; key'i olmayan bir oyuncu hiçbir şeyi değiştirmez. `drop_game` kalanını alır.

#### `keeps_the_part_of_an_account()`
Payı olmayan iki hesabın 20.000 key'i, ancak bir bölümünü tutan bir belleğe girer. Kendi payı olan üçüncü bir hesabın ilk key'i sonunda hâlâ oradadır; ikisi de en eski key'lerini ve yaklaşık aynı sayıda kaybetmiştir.

#### `keys_on_disk_take_memory()`
Diskteki 5 KB'lık yüz key, değerleri dışındaki her şeyle bellekte sayılır: her biri en az `kIndexOverhead`. Oyunun ve sunucunun sayıları birbirini tutar, `drop_game`'den sonra ikisi de eski yerindedir.

#### `a_player_has_its_own_limit()`
Bir oyuncu `kMaxPlayerKeys`'ten beş key fazla yazar: en eski beşi gitmiştir, diğerlerini hâlâ değiştirebilir ve başka bir oyuncunun key'i durur.

#### `shrinks_an_account()`
Diskte 700 key, sonra hesap küçük bir disk alır: sıradaki yazma en yeni key'leri bırakır ve sığandan fazlasını bırakmaz. 0 ile `shrink_account` kalanını alır.

#### `leaves_what_nobody_uses()`
Var olan belleğin elli katına sahip bir hesap tek bir key tutar. Üçte birer payı olan iki hesap belleği art arda doldurur: ikincisi, birincinin ödünç aldığını geri alır, birincinin payı tam kalır ve `keeps_promises` hâlâ doğrudur.

#### `shares_what_there_is()`
Yirmi hesaba var olan belleğin iki katı söz verilir ve onu doldururlar, sonra yarısıyla bir hesap daha gelir. Payı, kullanılan bütün payların beşte biridir; bu yüzden var olanın yaklaşık beşte birini alır, diğerleri kendilerininkinin bir bölümünü korur ve `keeps_promises` paylarının var olandan fazlasını kullandıklarını söyler.

### `Ansekai/backend/tests/code_test.cpp` — zamanında biten kod, gövdeler ve adımlar

`ansekai/plugins/vm.hpp` ve `ansekai/worlds/room_world.hpp` dosyalarını, oyunu olmayan bir `LoopMachine` içinde gerçek kodla test eder. `kSlowdown`, sanitizer'lı bir derlemeye on kat süre verir.

#### `machine_of(source)`, `tick(machine)`, `resident()`, `seconds_since(start)`
Özel yardımcılar: bu kodun yüklü olduğu bir makine, onun 100 ms'lik bir tick'i, bu sürecin tuttuğu bellek ve bir saat.

#### `the_library_keeps_the_time()`
Bir tick'e sığandan çok daha fazla işi olan altı `string.find`, `string.gsub`, `string.match`, `string.split` ve `table.sort` çağrısı zamanında `TimedOut` olarak biter.

#### `the_library_finds_the_same()`
Aynı fonksiyonlar, saate baktıkları yerlerin çevresinde de, bulmaları, bölmeleri ve sıralamaları gerekeni yine bulur, böler ve sıralar.

#### `bodies_come_and_go()`
Üç boydaki dünyalara, arada hiç adım olmadan 30.000 gövde katılır ve ayrılır. Bir dünya `maxBodies`'ten sonraki gövdeyi reddeder ve bir raycast, tek tek katılan 1500 gövdenin her birini bulur.

#### `trees_stay_shallow()`
Alışılmadık biçimde duran cisimler ve bölüm parçaları: Jolt'un ağaçları onları gezdiği dizilerin içinde kalır (`cmake/jolt-trees.cmake`).

#### `fast_bodies_end_in_time_and_hit()`
Cisimlerin içinden geçen binlerce 2B mermi ve mermiler arasındaki mermiler kodun süresiyle biter (`cmake/box2d-hits.cmake`). Verecek çifti kalmamış bir dünyada bir mermi duvarda durur ve orada kalır, bir yığın karolardan zemininde ve platformunda, uzaktaki bir kutu da kendi zemininde durur.

#### `pairs_fit_into_the_memory()`
Bütün cisimleri duvarların üstünde duran dört dolu 2B dünya: bir adımdan sonra makine sınırından ancak biraz fazlasını tutar.

#### `a_step_ends_in_time()`
Tek bir yerde 4096 gövde: adım tick'in süresiyle biter. 2B bir dünyada aynı sayıda daire: üç adım yarım saniyeden az sürer, çünkü çiftlerini almış bir dünya daha fazlasını aramaz. Sonra tek bir yerde 12.000 şekli ve aralarında 256 nesnesi olan bir `RoomWorld`: adım biter ve `late()` bunu söyler. Küçük bir sahne hiç geç kalmaz ve nesnesi olması gereken yere iner.

#### `a_full_machine_goes_too()`
Kod belleğini son bayta kadar doldurur ve bir sayı fırlatır: hata söylenir ve bu makinelerin yirmisinden sonra süreç öncekinden fazla bellek tutmaz. Uzun bir hata 2000 baytta kesilir, başka her değer ve boş bir metin "the code failed" olur. Metin olmayan baytlar, hatalarda ve log satırlarında, boyutunda kesildiğinde de UTF-8 olarak çıkar ve üst kısmı başarısız olan bir makinenin `step`'i onun hatasıyla cevap verir.

#### `a_value_keeps_the_time()`
Bir zamanlar büyük olan tek bir tabloyu 8000 kez tutan bir cevap: onu JSON'a çevirmek zamanında `TimedOut` olarak biter.

### `Ansekai/backend/tests/crashes_test.cpp` — sunucunun birlikte öldüğü kod

`ansekai/core/crashes.hpp` dosyasını test eder. Her "sunucu", `watch` çağıran, kod çalıştıran ve bir sinyalle ölen bir çocuk süreçtir (`fork`); test onun geride bıraktığını okur. Sinyalleri kendine ayıran sanitizer'lı bir derlemenin parçası değildir.

#### `dies(game, death, build)`, `fresh(build)`, `wrote(deaths, build)`, `too_deep(level)`
Özel yardımcılar: bu oyunun kodu çalışırken böyle ölen bir sunucu, sinyali döndürür; henüz kimsenin duymadığı ölümlerin oyunları; birkaç saniye önceki ölümlerin bir kaydı; ve yığını dolduran bir fonksiyon.

#### `a_game_it_died_with_twice_rests()`
Bir ölümden sonra oyunun kodu hâlâ çalışır, bir gün içindeki ikiden sonra dinlenir ve başka bir oyun dinlenmez. Ölümün sinyali neyse o kalır. `watch` bir ölümü bir kez söyler, dinlenme kalır ve başka bir derleme baştan başlar.

#### `a_rest_ends_and_gets_longer()`
Zamanlı kayıtlar: birbirinden uzak iki ölüm bir şeye mal olmaz, yakın iki ölüm bir güne, bir fazlası iki güne, sonra en çok dört güne. Yıllarca ileride olan bir saat kimseyi yıllarca dinlendirmez ve eski biçimdeki satırlar dışarıda kalır.

#### `an_account_rests_with_all_of_its_games()`
Bir hesabın iki ölümü bir şeye mal olmaz, üçüncüsü bütün oyunlarını dinlendirir, daha önce kimsenin görmediğini de. Hesabı olmayan ölümler yalnızca oyunu suçlar.

#### `an_admin_lifts_a_rest()`
`lift` bir oyunun ya da bir hesabın yeniden çalışmasını sağlar, şimdi ve sonraki açılıştan sonra; diğerleri dinlenmeye devam eder.

#### `a_signal_from_outside_ends_it_too()`
Başka bir sürecin gönderdiği bir sinyal sunucuyu hemen bitirir ve kimseye yazılmaz.

#### `a_death_without_code_blames_nobody()`
Hiç kod çalışmıyorken ölen bir sunucu suçlanacak bir şey bırakmaz.

#### `a_full_stack_is_written_too()`
Hiç yığın kalmadığında da kod yazılır.

#### `code_that_rests_says_why()`
Bir `LoopMachine` ve `inspect` dinlenen bir oyunun kodunu düz bir metinle reddeder, başka bir oyunun aynı kodu çalışır.

### `Ansekai/backend/tests/game_mail_test.cpp`: bir maile ne girebilir ve nereye gidebilir

[game_mail](../backend-game-mail/part-1.md)'in veritabanı gerektirmeyen parçalarını sınar: `forms.hpp`, `guard.hpp`, `letter.hpp`, `template.hpp` ve [`ready.hpp`](../backend-game-mail/part-3.md). Bir de [`aws.hpp`](../backend-site/part-2.md#includeansekaisiteawshpp-ve-srcsiteawscpp-aws-çağrılarının-imzası)'nin imzasını.

#### `addresses_are_strict()`, `hosts_are_names()`
İyi ve kötü adres ve host listeleri. Kötü olanlar: satır sonu, ikinci bir adres, tırnaklar, eski mail sunucularının başka bir host olarak okuduğu işaretler, `127.1` ve `0x7f.1` gibi sayılar, ASCII dışındaki harfler ve çok uzun adlar.

#### `texts_are_clean()`
Satır sonları, kontrol karakterleri ve gizli harfler bir satırdan çıkar. Aile emojileri, Farsça birleştiriciler ve İngiltere bayrağı kalır. Sınır harfleri sayar. İçinde `@` ya da bir köşeli işaret olan bir gönderen adı, geniş biçimiyle de reddedilir.

#### `headers_stay_one()`
Satır sonu ya da `=?` taşıyan bir metin base64 kelimelerine girer. İlki dışındaki her satır boşlukla başlar ve hiçbiri 76 işaretten uzun değildir.

#### `only_public_addresses()`
IPv4'ün özel aralıklarının iki ucu reddedilir, komşuları reddedilmez.

#### `the_test_server_is_one_name()`
Testlerin ayarı tek bir adı loopback'in tek bir adresine ve portuna götürür. IPv6 reddedilir. On iki yanlış ayar fırlatır.

#### `gift()`, `news()`, `wrong_with(content)`, `written(values)`
Özel yardımcılar: `gift()` 1.21.0'ın kaydettiği biçimde iyi bir şablondur, `news()` ise satırları ve iki dili olan bir şablon. Diğerleri bir şablonda neyin yanlış olduğunun kelimesini ve bu değerlerle mailini verir.

#### `templates_take_only_what_they_know()`
Okunan ve kaydedilen bir şablon aynı şekilde geri okunur. Değiştirilen her alan kendi kelimesini verir, `url(x)` için `invalid_color` gibi.

#### `nothing_typed_is_html()`
Her değerdeki, oyunun adındaki de, bir script etiketi metin kalır. Süslü parantez içindeki parametre olmayan bir ad olduğu gibi kalır ve bir değer adlar için yeniden okunmaz. İki tercih mailin iki sürümünde de durur.

#### `links_stay_with_the_developer()`
Adrese ya da telefon numarasına benzeyen bir ad, mailin bitmiş baytlarında da, tıklanacak bir şey değildir. Bir linkin değeri `%XX` olarak yazılır. Bir düğmenin gidemeyeceği adreslerin listesi.

#### `mails_have_an_end()`
Çok büyük bir şablon reddedilir, değerleriyle büyüyen `TooLarge` fırlatır. Birçok satır sonu tek boş satır olur. Eksik ve çok uzun değerler kelimelerini verir, bir linkin değeri olarak `..` reddedilir.

#### `templates_speak_languages()`
Tek bir tasarımın metinleri her dilde vardır. Dil adıyla bulunur, olmayan bir dilde şablonun dediği yapılır. 1.21.0'ın biçimi tek dilli bir şablon olarak okunur.

#### `parts_look_as_they_are_told()`
Bir parçanın renkleri, boyutları, köşeleri, boşlukları ve genişliği HTML'de durur, sınırlarının dışındaki bir değer kendi kelimesini verir.

#### `codes_keep_their_words()`
Kodlu bir mailin tasarımı görünüşünü değiştirir, söylediğini asla. İçindeki bir resim metin almaz, alt metni oyunun adıdır.

#### `pictures_are_only_pictures()`
Tek noktalık bir PNG: herhangi bir yerinden kesilince ya da herhangi bir baytı değişince resim değildir, sonundan sonraki hiçbir şey saklanmaz.

#### `only_known_headers_go_out()`
Bir mail dışarıdan `Reply-To`, `List-Unsubscribe` ve `List-Unsubscribe-Post` alır ve her birini tek satır yazar. Başka her ad ve içinde satır sonu olan bir değer fırlatır, `Bcc` ve Amazon'un başlıkları da.

#### `names_are_nobody_else()`
Daha uzun bir kelimenin içinde bir marka ya da görev taşıyanlar da dahil (`patriot-games`, `badminton`) uygun on iki ad ve başkası sanılabilecek yirmi ad: o yerine 0 ya da l yerine 1 ile, ya da tek kelimede iki görev (`supportteam`). Gönderenin adı için de aynısı: "Moonfall Support" kimin desteği olduğunu söyler, tek başına "Support" söylemez; başka bir alfabenin bizimkine benzeyen harfleri de bizimki sayılır. Ad olmayan dokuz biçim.

#### `a_day_has_its_number()`
Her plan için `mail_day`; admin'in planınkinden küçük ya da büyük bir sayısıyla, daha küçük bir plana geçince ve durdurulunca. `texts_a_day` bunun dörtte üçüdür.

#### `amazon_knows_the_signature()`
Saati duran iki çağrı: AWS'in test takımındaki "post-vanilla" örneği ve kuyruğa giden, imzasını başka bir programın yaptığı bir çağrı.

### `Ansekai/backend/tests/docs_search_test.cpp`: dokümanlarda arama

[`docs_search.cpp`](../backend-site/part-1.md#srcsitedocs_searchcpp--dokümanlarda-arama)'yi veritabanı olmadan sınar. Kelimelerin gerçek kökleri PostgreSQL'den gelir; burada `stems` sondaki "ing", "s" ve "e"yi keser, `kPages`'in beş küçük sayfası için bu yeter. Gerçek sayfalara `test_docs_mcp` sorar.

#### `stems(words)`, `found(index, question)`, `first(index, question, place)`
Özel yardımcılar: kökler, ilk 8 cevabın `rooms#ending` gibi yerleri ve en iyisinin bu olup olmadığı.

#### `pages_in_parts()`
Bölmeyi zorlaştıran her şeyin olduğu bir sayfa: kod bloğundaki yorumlar, içinde daha kısası olan bir `~~~~` bloğu, sonunda `##` olan bir başlık, iki kez gelen bir başlık, bağlantılı bir başlık, boşluksuz bir `##` ve dört boşluğun koda çevirdiği bir satır. Her bölüm bir sonrakinin başladığı yerde biter. Sayfanın adı anchor almaz, başka bir ilk başlık alır. Kimsenin kapatmadığı bir kod bloğu sona kadar sürer.

#### `one_heading()`
`below`, bir `##` başlığını altındaki `###`'lerle, bir `###` başlığını tek başına verir; büyük küçük harfe bakmaz, anchor'la da bulur. Olmayan bir başlık, boş bir başlık ve sayfanın adı için hiçbir şey vermez.

#### `questions()`
Tekil ve çoğul, bütün cümleler, aranan gibi başlayan kelimeler, bütün ve parça parça `ansekai.mail.send`, büyük küçük harfe bakmadan `AnsekaiClient`. "how do I", "isn't" ve işaretler hiçbir şey bulmaz; kimsede olmayan bir kelime diğerlerinden bir şey eksiltmez.

#### `many_parts()`
Aynı altı bölümü olan beş sayfa: cevapta 8 yer vardır, bir sayfadan en çok üç.

#### `pieces()`
Uzun bir metnin ortasında bir kelime ve iki ile üç baytlık harflerin arasında bir kelime: parçada kelime vardır, yarım harf yoktur ve en çok 600 bayttır.

### `Ansekai/backend/tests/mail_pictures_test.cpp`: maillerin QR kodları ve resimleri

[game_mail](../backend-game-mail/part-1.md#pixelshpp-ve-pixelscpp-bir-resmin-noktaları)'in resimlerini sınar: `pixels.hpp`, `qr.hpp`, `drawing.cpp` ve `template.hpp` içindeki yazı tipleri, QR kodlar ve resim adresleri. Veritabanı yoktur.

#### `painted(...)`, `with_sum(...)`, `png_with(...)`, `head_of(...)`, `card()`
Özel yardımcılar: iki renkten ya da gürültüden oluşan, saydam noktalı ya da noktasız bir resim. Elle yazılmış, toplamları hep doğru olan bir PNG parçası, dosyası ve başı. `card()`, iki QR kodu, iki şekilde duran bir resmi ve bir parametreden gelen bir resmi olan bir şablondur.

#### `pictures_come_back()`
`write_png`'nin yazdığı şey, yazabildiği her yol için aynı şekilde geri okunur ve `clean_png` içinde hiçbir şeyi değiştirmez.

#### `broken_pictures_are_none()`
Toplamları doğru, içeriği yanlış dosyalar: bayttan çok nokta, fazla bayt, 0 ve 1201 noktalık kenarlar, on altı bit, kademeler, var olmayan bir tür ve bir filtre, palette olmayan bir renk, kesilmiş bir dosya ve iki başı olan bir dosya. `read_png` hiçbirini almaz.

#### `pictures_get_a_shape()`
`cut_to` ortayı alır, bir nokta yüksekliğindeki bir resimde de. `fit_into` geniş bir resmin şeklini korur, üstünde ve altında saydam noktalar bırakır.

#### `codes_are_right()`
`ABCD-1234`'ün QR kodu, kare kare, başka bir kütüphanenin aynı maskeyle yaptığı gibi. Boş bir metin ve `kMaxQrText`'ten uzun bir metin hiçbir şey vermez. Güçlü bir kod hiçbir uzunlukta zayıf olandan küçük değildir.

#### `codes_can_be_seen()`
Karelerin her şekli, köşelerin her şekliyle, logolu ve logosuz. Her karenin ortasında resim, kodun dediği kadar koyu olmalıdır. Bir logo karelerin yirmide birini gizleyebilir, yuvarlak bir köşe kenarlarını kaybedebilir.

#### `mails_carry_them()`
`drawn`, `card()` için dört resim verir: iki QR kod, resmin bütünü ve aynısının kesilmiş hali. Önizleme kesilmiş olanı bütün alır ve bir QR kod logosuz da QR koddur. HTML'de ve metinde kodların taşıdığı şey vardır. Sonra başka yere götüren değerlerin bir listesi, her biri kendi parametresinin adıyla `bad_param`.

#### `only_what_a_camera_can_read()`
Bir QR kodun, bir yazı tipinin, bir yüksekliğin ve bir resim adresinin her yanlış alanı, kelimesiyle. Dördüncü bir QR kod `too_many_qrs` verir. Kodlu bir mailin tasarımı bir yazı tipi alır, ama ne bir QR kod ne de bir adresten gelen bir resim. Yazı tipi kullanmayan bir tasarım bu alan olmadan kaydedilir.

### `Ansekai/backend/tests/http_test.cpp` — HTTP parser, router ve response head

`ansekai/http/request.hpp`, `response.hpp` ve `router.hpp` dosyalarını test eder. Parser (ayrıştırıcı) bir soketten gelen ham baytları alır ve şunlardan birini söyler: tamam, daha çok bayt lazım, bozuk, çok büyük veya desteklenmiyor. HTTP sunucu kodu bunu her gelen bağlantı için çağırır.

#### Using declarations ve `ANSEKAI_CHECK`
`ParseStatus`, `Request`, `Response`, `Router` ve `parse_request` adlarını kapsama alır. Makro yukarıda anlatıldı.

#### `status_of(std::string_view data)`
Özel yardımcı. Yeni bir `Request` yapar, baytlar üzerinde `parse_request` çalıştırır ve yalnızca `status` değerini döndürür. Aşağıdaki testler tek satırlık kontroller için kullanır.

#### `parses_a_whole_request()`
Eksiksiz bir GET isteğinin `ParseStatus::Done` olarak ayrıştığını ve `consumed` değerinin tüm uzunluğa eşit olduğunu kanıtlar. Metot, yol ve sorgunun ayrıldığını kanıtlar (`/api/hello` ve `a=1`). Başlık aramasının büyük/küçük harfe bakmadığını (`host`, `X-NAME`), değerin etrafındaki boşlukların atıldığını (`"  value "` olur `value`), olmayan bir başlık için boş metin döndüğünü ve HTTP/1.1'in varsayılan olarak keep-alive olduğunu kanıtlar.

#### `reads_the_body()`
`Content-Length: 5` olan ve ardından `helloGET` gelen bir POST. Gövdenin tam olarak `hello` olduğunu ve `consumed` değerinin toplamdan 3 fazla baytın (`GET`) çıkarılmış hali olduğunu kanıtlar. Boru hattı (pipelined) istekler böyle çalışır: parser yalnızca kendi isteğini yer, gerisini sonraki çağrıya bırakır.

#### `waits_for_more_bytes()`
Kesik bir istek satırının (`GET / HT`) ve `Content-Length` değerinden kısa bir gövdenin hata değil `Incomplete` verdiğini kanıtlar. Sunucu bu durumda daha çok bayt bekler.

#### `refuses_bad_requests()`
Şunların `Invalid` olduğunu kanıtlar: HTTP sürümü yok (`NOT HTTP`), `/` ile başlamayan yol, iki noktası olmayan başlık satırı, sayı olmayan `Content-Length`. `Transfer-Encoding: chunked` için `Unsupported` döndüğünü kanıtlar (sunucu chunked gövdeleri okumaz).

#### `refuses_big_requests()`
Boyut sınırlarını kanıtlar. `ansekai::http::kMaxRequestSize` (16 KiB) değerinden uzun ve başlık sonu olmayan veri `TooLarge` verir. 99999999 değerli `Content-Length` `TooLarge` verir. 18446744073709551615 (en büyük 64 bit sayı) değerli `Content-Length` da `TooLarge` verir, yani taşma olmaz. Sonra ilginç kısım: gövdenin büyük olmasına izin verilse bile baş kısım (istek satırı artı başlıklar) `kMaxRequestSize` ile sınırlıdır. Bu boyutta bir baş kısım, sonu tam olsun olmasın, `TooLarge` olur. Ve `/api/game/plugins/save` adresine 100000 baytlık gövdeyle yapılan POST `Done` olur: bu rotanın büyük gövdeye izni vardır (kod yorumu, kod rotalarının büyük gövde aldığını söyler). Baş kısım sınırının nedeni, yorumdan: yavaş bir gövdenin her parçası sunucuyu baş kısmı yeniden ayrıştırmaya zorlar, bu yüzden büyük bir baş kısım çok CPU harcatır. (belirsiz: rota başına büyük gövde izninin tam olarak nerede uygulandığı; test yalnızca sonucu gösterir.)

#### `reads_connection_close()`
`Connection: Close` (büyük C, herhangi bir harf biçimi) değerinin `keep_alive()` sonucunu false yaptığını kanıtlar.

#### `router_finds_handlers_and_errors()`
`/ok` (gövde olarak `fine` döndürür) ve `/bad` (`std::runtime_error` fırlatır) ile bir `Router` kurar. Şunları kanıtlar: eşleşen metot ve yol handler'ı (işleyici) çağırır; bilinen bir yolda yanlış metot 405 verir; bilinmeyen yol 404 verir; istisna fırlatan handler 500 verir (istisna dışarı sızmaz).

#### `refuses_a_huge_body()`
`parse_head`'in, `kMaxBodySize` üstündeki bir `Content-Length` için, 2^64'e kadar ve ötesinde, `TooLarge` ve 0 boyut verdiğini, tam 2^48'i ise aldığını kanıtlar.

#### `reads_json_of_a_depth()`
`core::parse_json`'un iç içe 64 listeyi aldığını, 65'i bir nesnenin içinde de attığını ve 300.000'i çökmeden attığını kanıtlar. Bir metnin içindeki parantezler, tırnaktan önce hangi ters bölüler olursa olsun sayılmaz ve yan yana 500 liste derin değildir. `core::stored_json`, hiçbir double'ın tutamadığı bir sayı için null verir.

#### `answers_a_head_without_a_body()`
Router'ın bir `HEAD` için, var olan (405) ve olmayan (404) bir yolda, gövdesiz ve `Content-Length: 0` olan bir cevap verdiğini kanıtlar.

#### `writes_the_head()`
Gövdesi `abc` olan varsayılan bir yanıt için `response_head(response, true)` çıktısının `HTTP/1.1 200 OK` ile başladığını, `Content-Length: 3` ve `Connection: keep-alive` içerdiğini ve boş satırla (`\r\n\r\n`) bittiğini kanıtlar.

#### `main()`
Yukarıdakilerin hepsini sırayla çalıştırır ve `ok` yazar.

### `Ansekai/backend/tests/limits_test.cpp` — rate limiter ve IP kuralları

`ansekai/limits/limits.hpp` dosyasını test eder: `Limiter` (istekleri oyun başına ve IP başına, zaman pencerelerinde sayar), `Guesses` (hesapların yanlış şifreleri), `line_of` (bir IPv6 adresinin /48'i), `Policy` (kurallar artı izin ve engel listeleri), `parse_policy` (bir politikayı JSON'dan okur), `network_contains` (bir IP'nin `10.0.0.0/8` gibi bir CIDR ağının içinde olup olmadığı). Zamanı çağıran taraf `Clock::time_point` olarak verir, bu yüzden testler zamanı taklit edebilir.

#### Using declarations ve `ANSEKAI_CHECK`
`Clock`, `Limiter`, `network_contains`, `parse_policy`, `Policy`, `Scope` ve `json` adlarını kapsama alır.

#### `at(double seconds)`
Özel yardımcı. Saniye sayısını bir `Clock::time_point` değerine çevirir, böylece testler "100.1. saniyede" diyebilir. Sahte saattir.

#### `networks_match()`
`network_contains` için IPv4'ü (`/8`, `/25`, önek olmayan tam adres, her şeyi eşleyen `/0`), IPv6'yı (`/32`), IPv4'e eşlenmiş IPv6'yı (`::ffff:1.2.3.9` bir IPv4 ağıyla eşleşir) ve olumsuzları kanıtlar: bir IPv6 adresi hiçbir zaman IPv4 ağıyla eşleşmez, anlamsız metin (`not an ip`) false verir ve çökmeye yol açmaz.

#### `bad_policies_are_refused()`
Yerel lambda `rule(scope, window, max, block)` tek kurallı bir JSON politikası kurar. `parse_policy`'nin iyi bir kural için (kapsam `ip`, pencere 60, en çok 10, engel 0) değer döndürdüğünü, şunlar için ise hiçbir şey döndürmediğini (`has_value()` false) kanıtlar: bilinmeyen kapsam `moon`, pencere 0, en çok 0, negatif engel saniyesi, geçersiz izin adresi (`999.1.1.1`), 32'yi aşan önek (`/33`), boş önek (`10.0.0.0/`) ve nesne yerine dizi olan JSON. İyi bir izin listesi (`10.0.0.0/8`, `::1`) kabul edilir.

#### `block_time_is_kept()`
Politika: aynı IP kapsamı, pencere 10 sn, en çok 3, engel 60 sn. 100. saniyedeki üç istek geçer (`status == 0`). 100.1'deki dördüncü istek 429 verir ve `retry_after == 60` olur. 150. saniyede pencere çoktan bitmiştir ama engel bitmemiştir: hâlâ engelli, `retry_after == 11`. 161'de yine geçer. Yani engel tam süresi boyunca sürer ve geriye sayar.

#### `scopes_count_differently()`
`Scope::SameIp` adres başına saydığını (iki IP'nin her biri kendi sayacını alır) ve `Scope::AnyIp` tüm adresleri birlikte saydığını (tek hak ilk IP tarafından kullanılınca ikinci IP reddedilir) kanıtlar. IPv6 için aynı /64 içindeki adresler tek sayılır (`2001:db8:1:2::1` ve `2001:db8:1:2:ffff::9`: ikincisi reddedilir), başka bir /64 (`2001:db8:1:3::1`) ayrı sayılır. IPv6 içindeki IPv4 adresi (`::ffff:1.1.1.1`) önce geçer, sonra düz `1.1.1.1` reddedilir; yani tek bir sayacı paylaşırlar (kod yorumu bunların /64 gruplarından "ayrı sayıldığını" söyler; kontrol sonuçları aynı IPv4 anahtarı olduğunu gösterir).

#### `games_do_not_share_counts()`
`check` fonksiyonunun ilk argümanı bir oyun anahtarıdır. Aynı IP ve aynı politikaya sahip iki oyunun ayrı sayaçları olduğunu kanıtlar.

#### `the_window_slides()`
Politika: 10 sn pencere, en çok 4. 109.0'daki dört istek geçer. Zaman kovasının kenarını biraz aşan 110.5'te eski istekler hâlâ sayılır, yani 429 olur: kenardaki bir patlama sınırı iki katına çıkaramaz. 117.0'da geçer. Bu, sert bir sıfırlama değil kayan bir pencere (sliding window) olduğunu kanıtlar.

#### `lists_win_over_rules()`
`10.0.0.0/8` izin listesiyle, içerideki adres geçer, dışarıdaki `ip_blocked` koduyla 403 alır. Bir izin listesinin içindeki engel listesi girişi `10.0.0.5` ile o tek adres reddedilir (403) ve `10.0.0.6` geçer. Bu çağrılar `check` fonksiyonunun zamansız sürümünü kullanır (varsayılan: şimdi).

#### `a_flood_keeps_blocks()`
Büyük bellek güvenliği testi. Limiter IP tabloları tutar; milyonlarca yeni adres belleği doldurur, bu yüzden eski girişleri en uzun süredir görülmeyenden başlayarak atar. Test bir adresi (`9.9.9.9`) engelli yapar, bir diğerini (`8.8.8.8`) 352 istekli bir politikayla iki kez kullanır. Sonra 0.0005 sn arayla, üretilmiş farklı IPv4 adreslerinden 3.500.000 istek gönderir ve her 10000. adımda tahminci `8.8.8.8` bir istek yapar (bunların hepsi geçmelidir: tahminci meşguldür ve 352 sınırının altında kalır). Bundan sonra (1900. saniyede, 3600 sn'lik engel ve pencerenin içinde) hem `9.9.9.9` hem `8.8.8.8` 429 olmalıdır. Yeni adreslerden oluşan bir seli (flood) hâlâ kullanımda olan bir engeli veya sayacı dışarı itemeyeceğini kanıtlar. Bilerek yavaştır (3,5 milyon çağrı).

#### `guesses_count_the_wrong_ones()`
`Guesses(900, 10, 50, 3)`. Geri verilen yüz deneme sayacı sıfırda bırakır. Sonra tek bir adresten on deneme geçer, on birincisi 900 saniye bekler; başka bir adres ve başka bir hesap devam eder. Diğer adreslerden 39 deneme daha gelince hesap ellisini doldurmuştur: yeni bir adres üç deneme alır, sonra bekler. Sahibi kendi adresinden yirmi kez deneme alıp geri verir (`few` her seferinde true) ve yabancıların sayacı dolu kalır.

#### `lines_are_wide()`
Aynı /48'in iki adresinin `line_of` değeri aynıdır, farklı /48'lerdeki ikisininki değildir, bir IPv4 adresi de kendi hattıdır.

#### `main()`
On testi sırayla çalıştırır.

### `Ansekai/backend/tests/link_test.cpp` — TCP ve UDP oturumları ve sınırları

`ansekai/link/sessions.hpp` dosyasını ağ olmadan test eder: oturumları bir `SessionTable` yapar, test link sunucusunun çağıracağı şeyleri çağırır.

#### `messages_wait_for_their_turn()`
Bir modülün sıralı oturumu, 1 eksikken 3, 2, 5 ve 4 id'leri için 16 KB'lık mesajlar alır: beklerler, bir saat sonra da. 64 KB'nin üstüne bir bayt fazlası reddedilir; `waiting_bytes` ve ortak `held` 64 KB der. 1 gelince `turn` her birini sırayla verir ve iki sayaç da 0'a döner. İstemcisi hiçbir şey demeyen bir oturumda bekleyenler 5 saniye sonra durur, 11 saniye sonra gitmiştir (`give_up_waiting` zamanı argüman olarak alır). Bir modülde aynı mesajlar yeniden geldiklerinde sırasını korur, bir odada her biri geldiğinde çalışır.

#### `a_lost_move_holds_up_nothing()`
2 numaralı mesajın kaybolduğu bir oda oturumu: arkasındaki girdi hemen çalışır, bir çağrı onu 350 ms bekler ve o çağrının arkasındaki girdi arkasında kalır. Bir pong hepsini geçer. 2 yine de gelirse bir kez çalışır ve başka hiçbir şey yeniden çalışmaz. Zamanında gelen yerini korur, TCP üzerinde hiçbir şey beklemez. 9.000 hareketlik bir boşluktan önceki bir çağrı yine bir kez çalışır.

#### `gaps_stay_small()`
Bilerek açılan 100.000 boşluk, dört milyarlık bir boşluk ve en son numara: hiçbir zaman 65'ten fazla sıra ve 256'dan fazla atlanan id aralığı tutulmaz. UDP üzerindeki bir modülde sıradaki 32, diğer yerlerde 256 mesaj bekler, sonraki reddedilir ve yeniden geldiğinde yenidir. Geriye doğru gönderen bir istemci sınırların içinde kalır; bütün oturumların belleği doluyken yalnızca diğerlerinin beklediği mesaja yer vardır.

#### `one_lost_input()`
Saniyede 144 tane gelen bin girdiden biri kaybolur: diğer 999'u çalışır. Bir oyuncu bir boşluktan sonra hiçbir şey göndermezse sonuncunun ne zaman çalışacağını `goes_on` söyler.

#### `a_bad_network(seed, once, loss)`
Her türden 400 mesaj; onları yüzde 30'a kadar kaybeden, geç ve birden fazla kez getiren bir ağda, her seferinde başka bir tohumla 200 kez: gelen her biri tam bir kez çalışır, bir modülünkiler sırasıyla, ve geride hiçbir şey kalmaz.

#### `answers_are_kept()`
Aynı anda gelen 400 küçük cevabın son 320'si kalır, 13 saniye sonra da 64'ü. 1 MB'lık bir cevap, ne kadar büyük olursa olsun, yalnızca kendini bırakır. Sırasız bir oturumda 2 ile 321 arasındakilerden sonra gelen 1 id'li cevap kalır, 2'ninki gider. Oturum gidince `held` yine 0'dır.

#### `the_table_is_shared()`
Bir adres (her seferinde yeni bir adresiyle bir IPv6 /64'ü) 512 oturum alır, başka bir oyun için de artık alamaz; başka bir adres hâlâ alır. Sonra çok sayıda adres bir oyunu doldurur: 20000'de durur, başka bir oyun devam eder. `remove_game` yerleri geri verir, adreslere de.

#### `main()`
Hepsini çalıştırır ve `link tests passed` yazar.

### `Ansekai/backend/tests/realtime_test.cpp` — gerçek zamanlı yollar, erişim kuralları, WebSocket çerçeveleri, Hub

`ansekai/realtime/realtime.hpp` (`valid_path`, `parse_rules`, `Access`, `Reader`), `ansekai/realtime/hub.hpp` (`Hub`, kanallar) ve `ansekai/http/websocket.hpp` (`read_frame`, `make_frame`, `socket_accept_key`, `Opcode`, `FrameStatus`, `Frame`) dosyalarını test eder. Realtime canlı veritabanı/olay özelliğidir: istemciler yollara abone olur ve değişiklikleri duyar.

#### Using declarations ve `ANSEKAI_CHECK`
Yukarıdaki türleri adlandırır. Thread testi için `<thread>` ekler.

#### `masked(uint8_t first, const std::string &payload)`
Özel yardımcı. İstemciden sunucuya giden bir WebSocket çerçevesi (frame) kurar. `first` ilk bayttır (FIN biti, ayrılmış bitler, opcode). Maske sabit 01 02 03 04 baytlarıdır. Yük 126'dan kısaysa tek baytlık uzunluk kullanır; değilse 126 işareti artı iki baytlık uzunluk kullanır (yani yalnızca 65535 bayta kadar destekler). Yük baytları maskeyle XOR'lanır. Tarayıcılar çerçeveleri maskelemek zorundadır, gerçek bir istemci çerçevesi böyle görünür.

#### `test_paths()`
`valid_path` fonksiyonunu kanıtlar: `config/version` ve `a.b:c-d_e/1` kabul edilir (harfler, rakamlar, `. : - _ /`). Boş, başta eğik çizgi, sonda eğik çizgi, çift eğik çizgi, boşluk ve ASCII olmayan karakter (`ü`) reddedilir. 256 karakterlik yola izin verilir, 257'ye verilmez.

#### `test_rules()`
`defaultAccess` ve bir `paths` haritası olan JSON kurallarını ayrıştırır. `access_of(path)` fonksiyonunu kanıtlar: listede olmayan yol varsayılanı alır (`Players`); bir kural kendi yoluna ve altındaki her şeye uygulanır (`a`, `a/z` için geçerlidir; `a/b`, `a/b/c` için geçerlidir; en uzun eşleşme kazanır, bu yüzden `a` `Public` olsa da `a/b` `Server` olur); bir kural benzer bir ada uymaz (`ab`, `a-b` `Players` kalır); `c/d` üzerindeki `shared` üst yol `c`'ye ulaşmaz; `moon` gibi bilinmeyen bir değer `Public`'e düşer. JSON olmayan metin (`nonsense`) veya `{}` her şey için `Public` verir. (Son ikisi güvenli varsayılanın açık olduğunu gösterir, bu yüzden çağıran taraf kuralları kendisi koymalıdır.)

#### `test_frames()`
WebSocket kodunu kanıtlar:
- `socket_accept_key`, RFC 6455'teki örnek için doğru cevabı verir (`dGhlIHNhbXBsZSBub25jZQ==` girdisi `s3pPLMBiTxaQ9kYGzzhZRbK+xOo=` verir).
- `read_frame` maskeli bir metin çerçevesini okur: yük `hello`, opcode `Text`, `last` true, `consumed` 11.
- FIN kapalı (0x01) 1000 baytlık bir yük okunur ve `last` false olur (bir parça, fragment).
- Tam bir çerçevenin her kesik hali (tam boyuttan küçük tüm boyutlar) `Incomplete` döndürür, hiçbir zaman yanlış bir çerçeve döndürmez.
- Şunlar için `Invalid`: maske yok, ayrılmış bit set, bilinmeyen opcode, FIN olmayan bir kontrol çerçevesi (ping 0x09), 125 bayttan uzun kontrol çerçevesi ve 16 KiB'ı (`kMaxSocketMessage`) aşan yük.
- Tüm baytları 0xff olan 64 bitlik uzunluk `Invalid`'dir: çok büyük bir boyut kontrollerin ötesine taşamaz.
- `make_frame` sunucu çerçevelerini maskesiz yazar: `hi` olur `81 02 'h' 'i'`; 300 bayt 126 işaretini kullanır (`7e 01 2c`); 70000 bayt 70010 baytlık bir çerçeve yapar (64 bitlik uzunluk için 10 başlık baytı).

#### `test_hub()`
Tek thread'li Hub testi. `hub.channel(game, callback)` bir kanal döndürür; callback metni ve bir bool alır. Kanıtlar:
- `events`, `events/summer` ve `` (boş = her şey) yollarına `subscribe` hepsi başarılı olur. `Reader::Anyone` ile `events/summer/bonus` yoluna tek bir publish callback'i üç kez değil bir kez çağırır (bir olay, bir teslimat).
- `unsubscribe("")` sonrasında `eventsnew`, `events-old` (yol parçası olarak `events` altında değil) ve başka bir oyun `other` için yapılan publish duyulmaz.
- `Reader::Players` olayları yalnızca `set_player(true)` sonrasında duyulur; `Reader::Nobody` hiçbir kanala ulaşmaz; `set_player(false)` sonrasında yalnızca oyunculara özel olaylar durur.
- `clear()` tüm abonelikleri kaldırır.
- Bir kanal en çok 32 abonelik alır: 33. yeni yol (`path/32`) başarısız olur ama var olana yeniden abone olmak (`path/0`) sorun değildir.
- Kanal işaretçisi sıfırlandıktan sonra (kanal yok edilince) publish eski callback'i çağırmaz (ve çökmez).

#### `test_hub_threads()`
Dört thread, her biri 2000 tur yapar: bir kanal oluştur, `a`'ya abone ol, `a/b`'ye publish et. Publish sırasında kanallar gelip giderken çökme veya yarış (race) olmadığını kanıtlar (yorum, sanitizer'ların bunu okuduğunu söyler: ASan/TSan ile çalıştırılmak üzere tasarlanmıştır). Sonra duyulan olay sayısı en az 8000 olmalıdır (her thread her turda en azından kendi olayını duyar). `std::jthread` kullanır, yıkıcısı join eder; `threads.clear()` hepsini join eder. (Not: `std::atomic` kullanılır ama `<atomic>` dosyada doğrudan eklenmemiştir; başka bir başlık üzerinden gelir.)

#### `main()`
`test_paths`, `test_rules`, `test_frames`, `test_hub`, `test_hub_threads` fonksiyonlarını çalıştırır.

### `Ansekai/backend/tests/rooms_test.cpp` — wire formatı, oda durumu replica'sı, vuruş kontrolü geçmişi

Odalar ve eklentiler tarafından kullanılan üç şeyi test eder: `ansekai/wire/wire.hpp` (`Writer`, `Reader`, `to_json`, `Tag`: JSON yerine geçen sıkıştırılmış ikili biçim), `ansekai/plugins/replica.hpp` (`Replica` ve `Viewer`: oda durumu ve her oyuncunun gördüğü kısım) ve `ansekai/plugins/history.hpp` (`History`, `Shape`, `Kind`: sunucu tarafı vuruş kontrolleri ve geri sarma (rollback) hile önleme için cisimlerin son konumları).

#### Using declarations ve `ANSEKAI_CHECK`
Türleri adlandırır. `<cmath>` ve `<map>` ekler.

#### `value_of(const json &value)`
Özel yardımcı. Bir JSON değerini `Writer::json` ile yazar ve baytları döndürür. `Replica::set` fonksiyonuna verilen değerleri üretmek için kullanılır.

#### `struct Client`
İkili durum paketini anlayan küçük bir sahte oyun istemcisi. Alanlar: `names` (sayıdan anahtara), `state` (anahtardan değere), `seq` (son sıra numarası).
- `apply(packet)`: bir paketi `Reader` ile okur: ilk bayt `kState` olmalıdır; sonra bir sıra numarası (varint), bir `full` bayrak baytı, bir zaman (f64). `full == 1` ise her şeyi unutur. Sonra her biri varint sayısıyla başlayan üç liste: yeni adlar (id ve metin), değişen değerler (id, json; id bilinen olmalıdır), kaldırılan id'ler (anahtar ve ad silinir). Son olarak `reader.done()` true olmalıdır (artık bayt kalmamalı). Her adım `ANSEKAI_CHECK` ile kontrol edilir, yani bozuk bir paket testi abort eder. Paket düzeninin referansı budur: `kState, seq, full, time, [names], [values], [removed]`.

#### `values_round_trip()`
İkili biçimi kanıtlar:
- Metin (`Ömer`), tamsayılar, bir ondalık sayı, negatif ve büyük sayı içeren bir dizi, bir bool ve null içeren bir JSON nesnesi `Writer` ve `to_json` üzerinden birebir gidip gelir ve baytlar `value.dump()` çıktısından kısadır.
- Üç float'tan oluşan `Writer::vector(x, y, z)` 13 bayt tutar (bir etiket artı üç adet 4 baytlık float) ve `{x, y, z}` olarak geri okunur.
- Sonsuz ve NaN `null` olur: vektörde de (`x` ve `y` null, `z` 1.0) ve tek float olarak da.
- Metin geçerli UTF-8 olmalıdır: `é` sorun değildir; kesik bir dizi, gereğinden uzun kodlanmış dizi (`c0 af`), bir vekil (surrogate) (`ed a0 80`) ve bir nesnedeki bozuk anahtar null verir.
- Bozuk baytlar null verir: eldekinden fazlasını isteyen bir sayı ve veriden uzun bir metin uzunluğu.
Bunların hepsi, baytların güvenmediğiniz bir istemciden gelmesi yüzündendir.

#### `reliable_players_get_only_changes()`
Güvenilir bir izleyicisi (TCP benzeri) olan oda. `replica.set(key, bytes)` değişiklikleri hazırlar (stage); `flush()` onları işler (commit); `delta(viewer, time, binary)` o izleyici için paketi yapar. Kanıtlar:
- İlk delta iki anahtarı da taşır; istemci 2 anahtar görür. Değişikliği olmayan ikinci delta boştur (boş metin).
- `hp` 90 yapılır ve `position` aynı değere set edilir: yalnızca `hp` gönderilir, anahtar metni pakette yoktur (artık bir sayı olarak gider) ve paket 20 bayttan küçüktür. Yani aynı değerli yazmalar yeniden gönderilmez.
- Bir anahtarın `remove` edilmesi ve yeni bir anahtar: istemci kaldırılan anahtarı bırakır ve yenisini alır. `replica.keys(prefix)` o önekle başlayan anahtarları listeler.
- Bir JSON izleyici (`delta(..., false)`) `event` değeri `room.state`, `full` true ve adları olan bir `set` haritası içeren bir JSON metni alır.

#### `unreliable_players_resend_until_acked()`
`reliable = false` olan izleyici (UDP benzeri, paketler kaybolabilir). İlk paket "kaybolur". Daha fazla değişiklikten sonra sıradaki paket tek başına yine çalışır, çünkü anahtarları yeniden adlandırır (sunucu ilkinin ulaştığını bilmez). Sonra `replica.ack(viewer, client.seq)` sunucuya istemcinin o sırayı gördüğünü söyler: `viewer.base` o seq olur. Bir değişiklikten sonra yalnızca değişen değer gönderilir ve `time` anahtar adı artık pakette yoktur. Yani: onaylanana kadar yeniden gönder, sonra küçük gönder.

#### `removals_have_a_size()`
Tek bir değişiklik içinde gelip giden 100.000 anahtar geride hiçbir şey bırakmaz. Her biri 2000 uzun anahtarlı altmış değişiklik boyunca `memory()` küçük kalır: en eski silmeler unutulur. Ayak uyduran bir oyuncu değişeni alır, onları kaçıran durumun tamamını alır.

#### `a_removal_reaches_a_player_before_its_ack()`
Bir anahtar, oyuncunun henüz ack'lemediği bir pakette geldi ve silindi: silme, oyuncu ondan sonraki bir değişikliği ack'leyene kadar iki biçimde de söylenir.

#### `sphere(name, x, y, z, radius, part)`
Merkezi `a` olan `Kind::Sphere` türünde bir `Shape` döndüren özel yardımcı. `name` argümanı kullanılmaz.

#### `history_looks_back()`
`History(4)` 4 kare tutar (argüman kare sayısıdır; test, 0.25 sn aralıkla 0 ile 2.25 arasındaki karelerden sonra tutulan en eskinin 1.25 olduğunu gösterir). `part_index("body")` bir parça adı için küçük bir sayı verir. Kanıtlar:
- Hareketli küre hedef, 10 kare, x'te kare başına 1 birim. `newest()` 2.25 ve `oldest()` 1.25'tir.
- `raycast(time, origin, direction, max_distance, ignore_ids)` iki kare arasındaki bir zamanda hedefi aradaki konumda bulur (interpolasyon): id `target`, parça `body`, mesafe yaklaşık 9.5. Hedefin yakın olmadığı bir zaman ıskalar; id'yi yok saymak ıskalar; kısa bir en çok mesafe ıskalar.
- En eskiden daha eski bir zaman en eski kareyi kullanır. `overlap(time, point, radius, ignore)` 1 cisim bulur.
- `begin(time)` yeni bir kare başlatır ve `forget(id)` cismi yalnızca yeni kareden kaldırır: `at(2.5)` boştur, `at(2.25)` hâlâ onu içerir.
- Kapsül ve kutu: bir ışın 9.5 mesafesinde geriye bakan bir normalle (z yaklaşık -1) bir kapsüle (`pole`), 9.0'da bir kutuya (`crate`) ve 9.5'in üstünde bir mesafede kapsülün uç kapağına çarpar.
- 2D kipi (`flat = true`): `raycast2d` ve `overlap2d` düzlemde çalışır ve z'yi yok sayar. Işının z'si 7 olsa bile düz bir küreye çarpılır; devasa bir z boyutuyla düz bir kutuya çarpılır; sonuç noktasının z'si 0 ve normalin z'si 0'dır. Düzlemin dışındaki düz olmayan bir küre (`ball`, z 3) `raycast2d` ile yine de vurulabilir. Aynı ışın 3D'de (`raycast`) kaymış küreyi ıskalar. 2D yönü olmayan (yalnızca z) bir ışınla `raycast2d` hiçbir şey döndürmez. z'de uzak bir nokta için `overlap2d` 1, `overlap` (3D) hiç bulamaz. `at(1).front().shapes.front().flat` true'dur: bayrak korunur.

#### `main()`
Altı testi çalıştırır ve `rooms tests passed` yazar.

### `Ansekai/backend/tests/members_test.cpp` — üyeler arasında zamanında biten çağrılar

`ansekai/network/sockets.hpp`, `ansekai/http/collect.hpp`, `response_head`, `ansekai/network/homes.hpp` içindeki üye dinlenmesi ve `ansekai/network/network.hpp` içindeki `certify`, `certified` ve `open_addresses`'i test eder. `Pair` bir bağlantının iki ucudur, `timed` bir şeyin ne kadar sürdüğünü söyler.

#### `writes_end_in_time()`, `slow_readers_end_too()`
Hiçbir şey okumayan bir tarafa ve 20 ms'de bir 4 KB alan bir tarafa 16 MB: `write_all` süresi bitince vazgeçer.

#### `writes_break_and_arrive()`
Ortada ayrılan bir taraf yazmayı hemen bitirir. Kalırsa 8 MB eksiksiz varır.

#### `reads_end_in_time()`
20 ms'de bir bayt süreyi uzatmaz, sessizlik de uzatmaz ve erken biten bir bağlantı tam bir okuma değildir.

#### `connects()`
`connect` bir adres ve bir ad alır, kimsenin dinlemediği bir port için hemen -1 verir; `lookup` kendisine verilen aileye uyar.

#### `answers_have_a_limit()`, `headers_stay_one_line()`
`collect` on baytlık bir sınırla on bayt alır, sonrasında hiçbirini almaz. Bir gövdenin türündeki ya da bir başlıktaki satır sonu boşluğa dönüşür.

#### `members_rest()`
Arka arkaya üçüncü cevapsız çağrı bir üyeyi dinlendirir, cevap alan bir çağrı sayımı baştan başlatır ve başka bir üye etkilenmez.

#### `older_builds()`
Sürümlerle, arkalarında bir release numarasıyla ve sürüm olmayan metinlerle `protocol::is_older`.

#### `certificates()`
Bir sertifikanın herhangi bir alanındaki sayı, null, liste ya da nesne onu sertifika olmaktan çıkarır, istisna fırlatmadan. Öncesinde 2100 yılından bir sertifika varken `certify` ondan bir saniye sonrasını verir.

#### `addresses_stay()`
Adım adım `open_addresses`: ad sunucusunun cevap vermemesi bilineni, hiçbir şey bilinmiyorsa bütün listeyi tutar; yeni bir adres eskisini on dakika daha tutar; adresi olmayan bir ad başkalarının hiçbir şeyini açık tutmaz.

#### `main()`
Onları çalıştırır ve `members tests passed` yazar.

### `Ansekai/backend/tests/shares_test.cpp` — bir oyunun sunucudan aldığı

`ansekai/core/allowance.hpp`, `ansekai/plugins/code_cache.hpp`, bir plugin'in sunabileceği adlar (`ansekai/plugins/vm.hpp`) ve `db::id`'yi test eder.

#### Using declarations ve `ANSEKAI_CHECK`
`Allowance` ve `CodeCache` adlarını alır.

#### `a_second_of_threads()`
Saniyede 1000 mikrosaniyelik bir `Allowance` ve iki anahtar. `busy` 1500 harcar: şimdi ve 400 ms sonra zamanı yoktur, 600 ms sonra vardır; `quiet` bundan etkilenmez. `busy`'nin `waited` bir adımı 1500'de yine sıra alır, 2000'de almaz. Tam bir saniyelik adım (1.000.000 mikrosaniye) en çok üç saniyede geri ödenir; 1,9 saniye daha geçince hâlâ bekler, 2,1'de devam eder. Üç dakika sonra anahtar unutulur ve hiçbir şey almamış gibi başlar. Zamanlar dışarıdan verilir, hiçbir saat beklenmez.

#### `code_by_its_bytes()`
9000 baytlık bir `CodeCache` ve 3000'lik kayıtlar. Üçüncüsü, en uzun bekleyen kaydı götürür (`two`, çünkü `one` yeniden istenmiştir) ve bir çalıştırmanın hâlâ tuttuğu kod bütün kalır. Önbelleğin tamamından büyük kod saklanmaz ve hiçbir şeyi çıkarmaz. Aynı anahtar iki kez verilince bir kez sayılır.

#### `compiled_once()`
`plugins::compiled` kaynağı bir kez ister, sonra aynı işaretçiyi verir. Kaynak yoksa ya da derlenmiyorsa `nullptr` verir.

#### `names_of_a_plugin()`
Bir döngüde rpc kaydeden kodu derler ve üst kısmını `inspect` ile çalıştırır: 256 olur, 257 ve 60000 "at most 256 rpcs" ile biter. Sonra `run`, 300 rpc'den birini çağırır: fazlasıyla yayımlanmış bir sürüm çalışmaya devam eder.

#### `ids()`
`db::id` bir kimliği olduğu gibi, büyük harflisini küçük harflerle geri verir. Kimlik olmayan metinler (boş, bir kelime, yanlış bir rakam, yanlış bir tire, bir karakter fazlası) yalnızca sıfırlardan oluşan kimlik olur.

#### `main()`
Beşini çalıştırır ve `shares tests passed` yazar.

### `Ansekai/backend/tests/thread_pool_test.cpp` — şeritli adil thread pool

`ansekai/core/thread_pool.hpp` dosyasını test eder. Yapıcılar: `ThreadPool(unsigned threads, std::size_t queue_limit, std::size_t lane_limit = 0)` ve `PoolLimits` alan bir tane. `submit(lane, job)` bool döndürür (false = kuyruk, şerit ya da grup dolu); şeritsiz `submit(job)` da vardır. Şerit bir addır (bir oyun gibi); pool işleri şerit şerit sırayla çalıştırır, böylece gürültücü bir şerit diğerlerini aç bırakamaz.

#### Using declarations ve `ANSEKAI_CHECK`
Kapılar (gate) için `<future>` ve `<mutex>` ekler.

#### `lanes_take_turns()`
1 thread'li ve 16'lık kuyruklu pool. Tek thread, başladığını bildirdikten sonra bir kapıda (`shared_future`) bekleyen ilk `flood` işiyle meşgul tutulur. O tutulurken üç `flood` işi daha, bir `quiet` ve bir `other` kuyruğa alınır. Sonra kapı açılır. Sıra `flood 1, quiet, other, flood 2, flood 3` olmalıdır: şeritler arasında dönüşümlü (round robin), ilk gelen ilk hizmet değil. Yerel lambda `record(name, last)` adı mutex korumalı bir vektöre ekler ve son iş için `finished` değerini set eder. Pool kendi kapsamındadır, böylece sıra karşılaştırılmadan önce yıkıcısı bitirir.

#### `lane_limit()`
Pool `(1, 8, 2)`: 1 thread, kuyruk 8, şerit başına en çok 2 bekleyen iş. Thread tutulurken `flood` 2 iş kuyruğa alabilir ve üçüncü `submit` false döndürür; `quiet` hâlâ sığar, şeritsiz işler de bütün kuyruk dolana kadar sığar (beş tane daha, altıncısı reddedilir). Bir şeridin tüm kuyruğu dolduramayacağını kanıtlar. Kapı sonunda açılır, böylece pool kapanabilir.

#### `group_limits()`
`{.queue = 32, .lane = 4, .group = 8, .running = 2}` ile 4 thread'li bir pool. `flood` grubunun her biri kendi şeridinde duran on işi bir kapıda bekler: ikisi çalışır, grubun kuyruğu dolar, sonra grubun yeni bir şeridi de reddedilir. Başka bir grubun işi boş thread'lerde yine hemen çalışır ve selden yalnızca iki iş çalışmıştır. Kapı açılınca hepsi biter: grubun yerleri birer birer boşalır.

#### `lane_threads()`
`lane_running` 2 olan, grup limiti olmayan 4 thread'li bir pool. `flood` şeridinin altı işi bir kapıda bekler: ikisi çalışır. Aynı grubun `quiet` şeridinin işi yine hemen çalışır. Kapı açılınca kalan dördü de gelir.

#### `main()`
Dördünü çalıştırır ve `thread pool tests passed` yazar.

### `Ansekai/backend/tests/tokens_test.cpp` — oyuncu token'ları (JWT ve PASETO)

`ansekai/players/tokens.hpp` dosyasını test eder: `make_token_keys()` (yeni anahtarlar), `issue_token(type, keys, claims)`, `TokenCheck` (`Valid`, `Expired`, `Invalid`) döndüren `check_token(token, keys, game_id, now)` ve `TokenClaims`. Testteki token türleri: `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`.

#### Using declarations ve `ANSEKAI_CHECK`
Yukarıdaki beş sembolü adlandırır.

#### `kClaims`
Sabit `TokenClaims{"game", "player", "session", 1000, 2000}`: oyun id'si, oyuncu id'si, oturum id'si, veriliş zamanı 1000, bitiş zamanı 2000 (alan adları bu dosyada yoktur; sıradan okunur. belirsiz: tam alan adları).

#### `every_type_expires_on_time()`
Her token türü için: 1999 zamanında geçerli, tam 2000'de ve 9999'da `Expired`. Yani bitiş anının kendisi zaten süresi dolmuş sayılır.

#### `zero_never_ends()`
Bitişi 0 olan claim'ler: her tür için 4.000.000.000 zamanında bile geçerlidir. Farklı bir oyun id'si için kontrol `Invalid` verir. Ortasında bir karakteri değiştirilmiş token `Invalid` verir.

#### `other_games_and_changed_tokens_fail()`
Her tür için: yanlış oyun id'si `Invalid` verir; başka bir `make_token_keys()` çağrısından gelen anahtarlar `Invalid` verir; her 7. konumdaki tek bir karakteri değiştirmek hiçbir zaman `Valid` vermez.

#### `a_forged_old_token_is_invalid()`
Başka anahtarlarla imzalanmış ve zamanı 9999 olan (bitişi geçmiş) bir token `Expired` değil `Invalid` olmalıdır. Yorum: düzenlenmiş süresi dolmuş bir token "expired" görünseydi, bu saldırgana geri kalanın doğru olduğunu doğrulardı. Bu yüzden imza zamandan önce kontrol edilir.

#### `no_algorithm_tricks()`
Bir EdDSA token'ının başlığını `{"alg":"none","typ":"JWT"}` (base64) ile değiştirir: `Invalid`. Şunlar da `Invalid`: `a.b`, `a.b.c.d`, `v4.public.` (boş gövde) ve `...`. "alg none" saldırısı olmadığını ve bozuk biçimlerin çökmeye yol açmadığını kanıtlar.

#### `main()`
Beş testi çalıştırır.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `ANSEKAI_CHECK` | makro, her test dosyasında | yanlışsa dosya, satır ve koşul metniyle abort eder; release'te çalışır |
| `ansekai::http::kMaxRequestSize` | 16 KiB (16 * 1024) | bir HTTP istek başının en büyük boyutu; `refuses_big_requests` içinde test edilir |
| `ansekai::http::kMaxSocketMessage` | 16 KiB | en büyük WebSocket yükü; test 16 KiB + 1 değerini geçersiz olarak kullanır |
| Kanal başına Hub abonelikleri | 32 (testten) | 33. yeni yol abone olamaz |
| `valid_path` en büyük uzunluk | 256 (testten) | 257 reddedilir |
| limiter sel boyutu | 3.500.000 istek | `a_flood_keeps_blocks` içindeki selin boyutu |
| hub thread testi | 4 thread x 2000 tur | en az 8000 olay duyulmalıdır |
| `kState` | 0x93 | bir durum paketinin ilk baytı (`replica.hpp`) |
| `History(4)` | 4 kare | vuruş kontrolü testinde tutulan kareler |
| `Allowance` | saniyede 1000 us | `a_second_of_threads` içinde bir anahtarın zamanı |
| `CodeCache(9000)` | 9000 bayt | `code_by_its_bytes`'ın önbelleği |
| `ThreadPool(1, 16)`, `ThreadPool(1, 8, 2)` | thread, kuyruk sınırı, şerit sınırı | testlerde kullanılan pool boyutları |
| `ThreadPool(4, {32, 4, 8, 2})` | thread, kuyruk, şerit, grup, çalışan | `group_limits`'in pool'u |
| `ThreadPool(4, {32, 8, 16, 0, 2})` | aynısı, sonra `lane_running` | `lane_threads`'in pool'u |
| `kClaims` | game, player, session, 1000, 2000 | token testlerinde kullanılan claim'ler |
| `kMaxQrText` | 200 bayt | bir QR kodun en uzun metni, `codes_are_right` her uzunluğu dener |

## Isıran şeyler

- Çatı yok: ilk başarısız `ANSEKAI_CHECK` programın tamamını abort eder, bu yüzden sonraki hataları görmezsiniz. Her düzeltmeden sonra tek test programını yeniden çalıştırın.
- `a_flood_keeps_blocks` 3,5 milyon çağrı yapar; özellikle sanitizer'larla yavaştır.
- `test_hub_threads` ASan/TSan derlemeleri için tasarlanmıştır; sanitizer olmadan yalnızca çökmediğini kanıtlar.
- `thread_pool_test` kapıya ve `started` promise'lerine dayanır. `open.set_value()` öncesinde hiç bitmeyen bir iş eklerseniz test takılır. `lane_limit` içinde pool, kapı açıldıktan sonra yok edilir.
- `realtime_test.cpp` `<atomic>` dosyasını doğrudan eklemeden `std::atomic` kullanır. Bir başlık değişikliği onu bozabilir.
- `masked()` yalnızca 65535 bayta kadar yükü destekler (64 bitlik uzunluk biçimi yok).
- Ayrıştırılamayan kurallar için varsayılan açıktır (`Public`): `parse_rules("nonsense")`. Test bunu sabitler. Testi ve çağıranları değiştirmeden bunu "düzeltmeyin".
- Token testleri gerçek saati değil sabit zamanları (1000, 2000) kullanır, bu yüzden hiç kararsız olmaz. Böyle kalmalıdır.
- `limits_test`, `at()` ile sahte bir saat kullanır; `check` fonksiyonunun zamansız sürümleri gerçek saati kullanır (`lists_win_over_rules` içinde).
- Yeni bir test dosyası `tests/CMakeLists.txt` dosyasına eklenene kadar hiçbir şey yapmaz.

## Nasıl değiştirilir

1. Var olan bir dosyaya yeni bir test fonksiyonu eklemek: isimsiz namespace içinde `ANSEKAI_CHECK` kullanan `void my_case()` yazın, sonra o dosyanın `main()` fonksiyonundan çağırın. `main()` içindeki çağrıyı unutursanız hiç çalışmaz.
2. Yeni bir test programı eklemek: kendi `ANSEKAI_CHECK` makro kopyası ve bir `main()` ile `Ansekai/backend/tests/<name>_test.cpp` oluşturun, sonra `Ansekai/backend/tests/CMakeLists.txt` dosyasına `ansekai_add_test(<name>_test <name>_test.cpp)` ekleyin.
3. `tokens_test.cpp` dosyasına yeni bir token türü eklemek: adını üç `for (const char *type : {...})` listesine ekleyin (`every_type_expires_on_time`, `zero_never_ends`, `other_games_and_changed_tokens_fail`) ve `no_algorithm_tricks` testini aklınızda tutun.
4. HTTP parser'a yeni bir ayrıştırma hatası eklemek: `refuses_bad_requests` içine (boyutlar için `refuses_big_requests`) `status_of("...")` ve beklenen `ParseStatus` ile bir satır ekleyin.
5. Yeni bir rate limit kural türü eklemek: reddedilenler için `bad_policies_are_refused` testini genişletin ve `scopes_count_differently` yanına, zaman için `at()` kullanan bir davranış testi ekleyin.
