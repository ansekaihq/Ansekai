# backend-office — bölüm 2: değişiklik kaydı

## Baştan sona nasıl çalışır

1. Bir main başlar. `log::run` etrafına bakar: diskte yer var mı, bu sunucu kayıt tutuyor mu? `keeper::arm` listedeki tablolara sırayla trigger'larını verir ve hiçbirini bir andan uzun beklemez.
2. `keeper::begin` trigger'lara yazma izni verir. `keeper::copy_one` tabloların gölgesini birer birer çıkarır.
3. Biri bir hesabı değiştirir. Trigger aynı transaction'da bir satır yazar: ya ikisi de kaydedilir ya hiçbiri.
4. `keeper::number` saniyede bir, kaydedilmiş satırları alır, onlara bir paket verir ve gölgenin üzerinde oynatır.
5. Dakikada bir trigger'lar on dakika daha alır, eski satırlar gider ve bir sorun olup olmadığına bakılır.
6. Gece üçte `keeper::compare` her tabloyu okur ve gölgesiyle karşılaştırır.

## Dosyalar

### `tables.cpp` — liste

Veritabanındaki her tablo için bir satır; kayıtta olmayanlar için de. `struct Table`:

| Alan | Anlamı |
| --- | --- |
| `belongs` | `Main`, `Both` (bazı sütunlar her sunucunun kendisinindir), `Game`, `Server` |
| `kept` | `Rows` her değişiklik, `Gone` yalnızca giden satırlar, `No` |
| `back` | `--undo` ne yapabilir: `Rows`, `Changes` (giden bir satır yedek ister), `Money` (yalnızca giden satırlar, tablonun adı yazıldıktan sonra), `No` |
| `key` | Bir satırı adlandıran sütunlar. Tekil olmaları gerekmez, anahtarı olmayan tablo bütün sütunlarını yazar |
| `apart` | Asla girmeyen sütunlar: resimler, sayaçlar, bu sunucunun kendisinin olanlar |
| `marked` | Yalnızca özeti giren sütunlar, `password_hash` gibi |
| `fixed` | Yerinde duran bir satırda `--undo`'nun olduğu gibi bıraktığı sütunlar |

Sıra, satırların geri gelebileceği sıradır: hesap, oyunlarından önce.

#### `row_of(table, columns, alias)`, `key_of(table, alias)`
Kaydın yazdığı biçimiyle bir satırın SQL'i. Zamanlar UTC'ye, işaretli sütunlar özetlerine çevrilir. Trigger'lar, gölgeler ve `--undo` hepsi bunu kullanır; aynı satır hepsi için aynı metindir.

#### `trigger_sql(table, columns)`
Bir tablonun fonksiyonu ve trigger'ları. Fonksiyondaki her şey `BEGIN ... EXCEPTION WHEN OTHERS` içindedir: buradaki bir hata `office.log_lost`'u ilerletir, değişikliği asla durdurmaz. `apart` sütunları olan tablonun, `UPDATE OF <sütunlar>` ile her satır için bir trigger'ı vardır: yalnızca başka bir sütun değiştiğinde PostgreSQL onu çağırmaz, bir oyuncunun kaydı da `users` üzerinde tam bunu yapar. Diğerlerinin her ifade için bir trigger'ı vardır.

### `keeper.cpp` — adımlar

#### `arm(database)`
Her tablonun SQL'ini, trigger'larının kurulduğu SQL ile karşılaştırır (`log_armed.mark`); farklıysa, biri eksikse ya da biri kapatılmışsa yeniden kurar. Meşgul olan tabloların adlarını verir.

#### `follow_migration(database)`, `step_aside(database)`
`run_migrations` çağırır. İlki, sütunları değişen tabloların trigger'larını dosyanın transaction'ında yeniden kurar. İkincisi, sütun adı söyleyen trigger'ları kaldırır; yalnızca PostgreSQL'in onlar yüzünden reddettiği bir dosya için.

#### `lengthen(database, look)`, `begin(database, look)`, `end(database, why)`, `clear(database)`
İzin. `lengthen`, süre daha önce dolduysa false verir: biri satır bırakmadan bir şey değiştirmiş olabilir. O zaman `begin` baştan başlar, kayda `away_since` yazar ve bütün gölgeleri yeniden çıkarttırır. `end` trigger'ları durdurur. `clear` sonra tabloları boşaltır; gece yedeği gibi biri onları okurken false verir, o zaman bir sonraki bakış yapar.

#### `number(database)`
Bekleyen satırlara paket verir. Aynı veritabanındaki başka bir sunucu bunu yaparken boş döner. `REPEATABLE READ` transaction'da çalışır: başta ne görürse onu alır.

#### `copy_one(database)`, `compare(database, table)`
İkisi de önce satırlara numara verir, böylece tablo ve gölge aynı andandır. `compare` kaç satırın farklı olduğunu verir ve gölgeyi düzeltir.

#### `sweep(database, most)`
Yedi günden eski satırlar gider. Satırlar `most` değerinin yarısını aşarsa önce 1000'den fazla satırı olan kayıtlarınki en yeni 100'e iner, sonra en eski paketler gider.

#### `missed(database)`
Geçen seferden beri `number` ya da `compare`'in bulduğu, satırları kaydın dediği gibi olmayan tablolar. Her biri adminlere söylenir.

#### `lost(database)`
`office.log_lost`'un, trigger'ların süresi son kez uzatıldığından beri ne kadar ilerlediği. Bu yeri `office.log_batches` içine yazar, `away_since` ve eksik satır sayısıyla; böylece `--undo` onu sonra söyleyebilir.

### `log.cpp` — thread

`class Log`, bir sunucunun kendi kaydı hakkında bildiklerini tutar: açık mı, bir daha ne zaman bakacak, kaç kez satır kayboldu. `step()` saniyede bir çalışır. Satırlar her şeyden önce gelir: alınamıyorlarsa izin uzatılmaz ve trigger'lar kendiliğinden durur. `turn_off` adminlere bir kez söyler, nedeni `log_word.why` içinde durur. Kaybolan bir satırdan sonra her tablo karşılaştırılır; hiçbiri farklı değilse `tell_of_lost` adminlere satırın kendisini söyler.

`head(database)` son paketin numarasını, paketini ve zincirini verir; kayıt kapalıyken boştur.

### `undo.cpp` — komutlar

`undo(database, words)`, `--undo` sonrasındaki kelimeleri alır: bir tablo, iki an, `--key`. `print_reach` kaydın ne zamandan beri bir şey bildiğini, ne zaman kapalı olduğunu ya da satır kaybettiğini ve şu an kapalı olduğunu söyler. `plan_of` ne olacağını toplar, `print` aynı transaction'ların aynı sütunlarını değiştirdiği satırları bir araya toplar ve her grubun ilk 50'sini gösterir, `agreed` eveti bekler, `put_back` ve `change_back` yapar; her satır kendi transaction'ında. `refusal`, bir satırın neden gelmediğini SQL olarak söyler. `change_back`, bir plan geri dönerken o aradaki `plan_history` satırlarını da götürür. `print_others`, listede ondan sonra gelen ve aynı adımlarda satır kaybeden tabloları sayar.

`shown(text)`, veritabanından gelen metni terminal için temizler. Bir satırdan çıkan her şey için onu kullan.

`forget(database, words)`, zaten silinmiş bir hesabın id'sini alır.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
| --- | --- | --- |
| `ANSEKAI_LOG_MEGABYTES` | 1024 | Kaydın en çok tuttuğu yer. 0 kayıt tutmaz ve trigger'ları kaldırır |
| `ANSEKAI_LOG_SPARE_MEGABYTES` | 2048 | Diskte boş kalan yer. Başlamak için ayrıca kaydın tamamına yer ister |
| `ANSEKAI_LOG_MINUTE` | 60 | İki bakış arasındaki saniyeler, yalnızca testler değiştirir |
| `ANSEKAI_LOG_COMPARE_EVERY` | 0 | İki karşılaştırma arasındaki saniyeler, 0 gecede birdir, yalnızca testler değiştirir |
| `kKeepDays` | 7 | Bir satırın kaldığı süre |
| `kLooksOfWord` | 10 | Trigger'ların sunucu olmadan sürdürdüğü bakış sayısı |
| `kLooksOff` | 60 | Kendini kapattıktan sonra yeniden deneyene kadarki bakış sayısı, her seferinde iki katı |
| `kLostLooks` | 3 | Art arda satır kaybedilen bakış sayısı, sonra kendini kapatır |
| `kBusyRow`, `kBusyKeep` | 1000, 100 | Tek bir kaydın satırları bu sayıyı aşınca önce onlar gider, bu kadarı kalır |

## Dikkat edilecekler

- `session_replication_role = replica` ile çalışan biri kaydın yanından yazar. Karşılaştırma bunu bulur ama önceki değer kaybolmuştur.
- Bir satırın zamanı, ifadesinin çalıştığı andır; sırayı `id` verir. Aynı kayda dokunan iki transaction'ın id'leri doğru sıradadır, çünkü ikincisi birinciyi beklemiştir.
- Aynı anahtarlı iki kayıt gölge için sorun değildir, onları sayar.
- `office.log_fresh` tablosuna herkes yazar. Onu asla kilitleme, nedensiz index ekleme.
- Kayıt başlamadan önce açılmış bir transaction, bitene kadar dokunduğu tabloların gölgesini bekletir.

## Nasıl değiştirilir

[ARCHITECTURE](../../../backend/src/office/ARCHITECTURE.tr.md#nasıl-değiştirilir): yeni tablo, yeni sütun, trigger'da başka SQL.
