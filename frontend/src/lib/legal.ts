import type { Language } from "@/lib/i18n";

// The terms, the privacy policy and the refund policy in both languages of the site
// Who sells is set on the admin side and fills {name}, {address}, {email} and {country}, {site} is the domain of this site
// The version is the day of the last change, the backend keeps it with every acceptance and has the same one

export const legalVersion = "2027-01-01";

export type LegalDocument = "terms" | "privacy" | "refunds";

export type Legal = { name?: string; address?: string; email?: string; country?: string };

type Section = { heading: string; paragraphs: string[] };

type Text = { title: string; lead: string; sections: Section[] };

export const legalPaths: Record<LegalDocument, string> = { terms: "/terms", privacy: "/privacy", refunds: "/refunds" };

const english: Record<LegalDocument, Text> = {
  terms: {
    title: "Terms of Service",
    lead: "These terms are an agreement between you and {name}, who runs {site}. By creating an account or buying a plan you accept them.",
    sections: [
      {
        heading: "1. Who we are",
        paragraphs: ["{site} is run by {name}, {address}, {country}. You can reach us at {email}."],
      },
      {
        heading: "2. The service",
        paragraphs: [
          "Ansekai is a backend for games: accounts and players, data, realtime, rooms, server code, files and the tools around them. You use it through the panel, the API and the SDKs.",
          "We work to keep the service available and your data safe, but it is provided as it is. We may change, improve or stop parts of it; a change that takes away something you pay for is told in advance.",
          "Rooms run in the memory of our servers and live 24 hours at most. A room also ends when its server restarts for an update or maintenance, or fails, and then its code may not get to run before it ends. What a room holds only in its memory ends with it and can't be brought back: keep what must last in Player Data, the realtime database or the cache, as the documentation explains.",
        ],
      },
      {
        heading: "3. Your account",
        paragraphs: [
          "You need an account with a working email to use the panel. You are responsible for what happens under your account and for keeping your password and deploy keys safe. Tell us at {email} if you think someone else got into your account.",
          "You must be old enough to make a binding agreement where you live, and you may only create an account for a company if you may act for it.",
        ],
      },
      {
        heading: "4. Plans and payment",
        paragraphs: [
          "Our order process is conducted by our online reseller Paddle.com. Paddle.com is the Merchant of Record for all our orders. Paddle provides all customer service inquiries and handles returns.",
          "Paid plans renew every month or every year, as you chose, until you cancel. Prices and what each plan includes are shown on the plans page and at checkout, taxes are added by Paddle where they apply.",
          "Each plan includes an amount of use every calendar month, shown with the plan on the plans page and at checkout. Use means traffic, file downloads, plugin runs above those the plan includes, compute, memory, loop ticks and the mails your games send from an address of ours, at the rates shown in the panel.",
          "Use above the included amount (overage) is only possible up to the overage limits you set in the panel: one for your account and one for each game, never more for the games together than for the account. The limits are $0 until you change them, which means no overage. Overage needs a running paid subscription; on the free plan, during a trial or while a payment is due, the limits allow nothing.",
          "When a limit is reached, use that costs stops for the rest of the month or until you raise the limit: plugins, loops, rooms, the realtime database, the cache, file downloads and the mails your code sends from an address of ours. Sign in, player saves and mails with codes go on. Our servers check the limits every few seconds, so use can pass a limit by what happens within that time; that part is only charged if you raise the limit later in the same month.",
          "Overage is charged every week to the payment method of your subscription, once it is more than one dollar; a smaller amount waits for the next week. When you cancel, the overage not charged yet is charged right away if it is more than one dollar, then the subscription is canceled; overage until the subscription ends is charged in its last day. An amount under one dollar that is still not charged three months later is dropped.",
          "A running subscription keeps its plan and its interval. To move to another plan, cancel it: you keep your plan until the end of the period you paid for, then you can buy a new one. If a payment fails, Paddle tries again for some days; if it never goes through, the subscription ends and your account moves to the free plan.",
        ],
      },
      {
        heading: "5. Refunds",
        paragraphs: ["Refunds follow our Refund Policy at {site}/refunds."],
      },
      {
        heading: "6. Acceptable use",
        paragraphs: [
          "You may not use the service to break the law, to harm others, to send spam or malware, to attack or probe other systems, to get around the limits of your plan, or to store content you have no right to. We may suspend an account that does, and we will tell you why unless the law or the safety of others stops us.",
          "All games share the domain of our mail addresses. Send mails from there only to players who expect them. When many of your mails come back or are reported as spam, we hold back the mails your code sends, or all of them, until it is solved, and tell you.",
        ],
      },
      {
        heading: "7. Your games and the data of your players",
        paragraphs: [
          "Your games, your code and the data your players create stay yours. You give us only the rights we need to run the service for you.",
          "For the data of your players you are the controller and we process it on your behalf, only to run the service: we don't sell it, use it for advertising or look into it except to keep the service working and safe. You are responsible for telling your players how their data is used and for having a legal basis for it.",
        ],
      },
      {
        heading: "8. Liability",
        paragraphs: [
          "As far as the law allows, we are not liable for indirect or consequential damage, lost profits or lost data, and our total liability is limited to what you paid us in the twelve months before the claim. Nothing in these terms limits liability that the law doesn't let us limit.",
        ],
      },
      {
        heading: "9. Ending",
        paragraphs: [
          "You can delete your games and close your account at any time. We may end the agreement if you seriously break these terms. After an account is closed its data is deleted within 30 days, except what the law requires us to keep.",
        ],
      },
      {
        heading: "10. Changes and law",
        paragraphs: [
          "We may update these terms; an important change is told by email or in the panel before it takes effect, and the date above changes with every version. These terms are governed by the laws of {country}, without affecting the rights consumers have where they live.",
        ],
      },
    ],
  },
  privacy: {
    title: "Privacy Policy",
    lead: "This policy tells what personal data {name} collects when you use {site}, why, and what you can do about it.",
    sections: [
      {
        heading: "1. Controller",
        paragraphs: ["{name}, {address}, {country} is responsible for your data. Write to {email} for anything about your data."],
      },
      {
        heading: "2. What we collect",
        paragraphs: [
          "Account: your email, display name, a hash of your password (never the password itself) or your Google account if you sign in with Google.",
          "Use of the service: your games and their settings, your code, the usage of your plan, and the logs the service needs to run and stay secure, including IP addresses and times of sign ins.",
          "Payments: Paddle collects your payment details as the Merchant of Record. We receive your customer number, the subscription, its status and invoices, never your card.",
          "Mails: the codes, notices and answers we send you and you send us.",
          "Where you came from: some links to {site} have a short name in them, like ?from=news. If you create an account after opening one, that name stays with your account, so we know which links are useful. It is the same name for everybody who opens the link, only we see it, and nothing is kept in your browser for it.",
        ],
      },
      {
        heading: "3. Why we use it",
        paragraphs: [
          "To give you the service you signed up for (the agreement), to bill it and keep records the law asks for (legal duty), and to keep the service secure, fix problems and learn which links bring people here (legitimate interest). We don't sell your data or use it for advertising.",
        ],
      },
      {
        heading: "4. Who receives it",
        paragraphs: [
          "Paddle, for payments, taxes and invoices; the companies that host our servers; our mail provider, for the mails we send; Amazon Web Services, for the mails games send from an address of ours; Google, only if you sign in with Google. Each of them only gets what it needs and is bound to protect it. We give data to authorities only when the law requires it.",
          "Some of them work outside your country. Where data leaves it, we rely on the safeguards the law requires, such as standard contractual clauses.",
        ],
      },
      {
        heading: "5. The data of your players",
        paragraphs: [
          "The data your games keep about their players is handled on your behalf as described in the Terms of Service. Players should ask the developer of the game about it first.",
        ],
      },
      {
        heading: "6. How long we keep it",
        paragraphs: [
          "Account data stays while your account is open and is deleted within 30 days after you close it. Invoices and payment records are kept as long as tax law requires. Security logs are kept for a limited time and then deleted. What changes in your account, like an old email address, stays for up to 7 days in a log that is only there to repair mistakes, and is then deleted. Backups hold what was deleted for up to four more weeks, until newer ones take their place. Outside of the server it was on they lie encrypted, on other servers of the service and on a computer of the operator, and only the operator can open them.",
        ],
      },
      {
        heading: "7. Cookies",
        paragraphs: ["We only use the cookies the site needs to keep you signed in and safe. There are no advertising or tracking cookies."],
      },
      {
        heading: "8. Your rights",
        paragraphs: [
          "You can ask to see, correct, delete or take a copy of your data, to restrict or object to how it is used, and to withdraw a consent you gave. Write to {email}; we answer within 30 days. You can also complain to the data protection authority where you live.",
        ],
      },
      {
        heading: "9. Changes",
        paragraphs: ["We may update this policy; the date above changes with every version and an important change is told by email or in the panel."],
      },
    ],
  },
  refunds: {
    title: "Refund Policy",
    lead: "We want you to be happy with what you pay for. This is how refunds work at {site}.",
    sections: [
      {
        heading: "1. 14 days, no questions",
        paragraphs: [
          "If you aren't happy with a plan, ask for a refund within 14 days of your first payment for it and you get the whole amount back, without giving a reason.",
        ],
      },
      {
        heading: "2. What isn't refunded",
        paragraphs: [
          "Renewals of a subscription after its first payment, and overage, which pays for use that already happened, aren't refunded except where the law requires it. You can cancel any time: the subscription then ends at the end of the period you paid for and nothing more is charged.",
        ],
      },
      {
        heading: "3. How to ask",
        paragraphs: [
          "Our payments are handled by Paddle, the Merchant of Record of our orders. Ask through the link in the receipt Paddle sent you, at paddle.net, or write to us at {email} with the email of your account. A refund goes back to the payment method you used, usually within a few days of being approved.",
        ],
      },
      {
        heading: "4. Your rights",
        paragraphs: ["This policy doesn't limit the rights consumers have by law where they live."],
      },
    ],
  },
};

const turkish: Record<LegalDocument, Text> = {
  terms: {
    title: "Kullanım Şartları",
    lead: "Bu şartlar, sen ile {site} sitesini işleten {name} arasındaki sözleşmedir. Hesap açarak ya da bir plan satın alarak bu şartları kabul etmiş olursun.",
    sections: [
      {
        heading: "1. Biz kimiz",
        paragraphs: ["{site}, {name} tarafından işletilir. Adres: {address}, {country}. Bize {email} adresinden ulaşabilirsin."],
      },
      {
        heading: "2. Hizmet",
        paragraphs: [
          "Ansekai oyunlar için bir backend hizmetidir: hesaplar ve oyuncular, veri, realtime, odalar, sunucu kodu, dosyalar ve bunların araçları. Hizmeti panel, API ve SDK'lar üzerinden kullanırsın.",
          "Hizmetin ayakta ve verilerinin güvende olması için çalışırız, ancak hizmet olduğu gibi sunulur. Hizmetin bölümlerini değiştirebilir, geliştirebilir ya da durdurabiliriz; ücretini ödediğin bir özelliği kaldıran bir değişiklik önceden bildirilir.",
          "Odalar sunucularımızın belleğinde çalışır ve en fazla 24 saat yaşar. Bir oda, sunucusu güncelleme ya da bakım için yeniden başladığında ya da arıza verdiğinde de sona erer; bu durumda kodu, oda bitmeden çalışamayabilir. Bir odanın yalnızca belleğinde tuttuğu veri onunla birlikte sona erer ve geri getirilemez: kalıcı olması gerekeni, belgelerde anlatıldığı gibi Player Data'da, gerçek zamanlı veritabanında ya da önbellekte sakla.",
        ],
      },
      {
        heading: "3. Hesabın",
        paragraphs: [
          "Paneli kullanmak için çalışan bir e-posta adresiyle açılmış bir hesap gerekir. Hesabında olanlardan, şifreni ve deploy anahtarlarını güvende tutmaktan sen sorumlusun. Hesabına başkasının girdiğini düşünüyorsan {email} adresine bildir.",
          "Yaşadığın yerde bağlayıcı bir sözleşme yapabilecek yaşta olmalısın; bir şirket adına ancak onu temsil etmeye yetkiliysen hesap açabilirsin.",
        ],
      },
      {
        heading: "4. Planlar ve ödeme",
        paragraphs: [
          "Sipariş sürecimiz çevrimiçi satıcımız Paddle.com tarafından yürütülür. Paddle.com tüm siparişlerimizin satıcısıdır (Merchant of Record). Müşteri hizmetleri taleplerini ve iadeleri Paddle yönetir.",
          "Ücretli planlar, seçtiğin şekilde her ay ya da her yıl, iptal edene kadar yenilenir. Fiyatlar ve her planın içerdikleri plan sayfasında ve ödeme ekranında gösterilir; geçerli olduğu yerlerde vergiyi Paddle ekler.",
          "Her plan her takvim ayı belirli bir tutarda kullanım içerir; bu tutar planlar sayfasında ve ödeme sırasında planın yanında gösterilir. Kullanım; trafik, dosya indirme, planın içerdiklerinin üstündeki plugin çalıştırmaları, işlem gücü, bellek, döngü tick'leri ve oyunlarının bizim adreslerimizden gönderdiği maillerdir; panelde gösterilen birim fiyatlarla hesaplanır.",
          "Dahil tutarın üstündeki kullanım (aşım), yalnızca panelde belirlediğin aşım limitlerine kadar mümkündür: biri hesabın, biri her oyunun için; oyunların toplamı hiçbir zaman hesabın limitini geçemez. Sen değiştirene kadar limitler 0 $'dır, yani aşım kapalıdır. Aşım için süren ücretli bir abonelik gerekir; ücretsiz planda, deneme süresinde ya da ödemesi geciken bir abonelikte limitler hiçbir aşıma izin vermez.",
          "Bir limite ulaşıldığında, ücretli kullanım ay sonuna ya da limiti yükseltene kadar durur: plugin'ler, döngüler, odalar, realtime veritabanı, önbellek, dosya indirmeleri ve kodunun bizim adreslerimizden gönderdiği mailler. Giriş, oyuncu kayıtları ve kod mailleri çalışmaya devam eder. Sunucularımız limitleri birkaç saniyede bir kontrol eder, bu yüzden kullanım o süre içinde olanlar kadar limiti geçebilir; bu kısım ancak aynı ay içinde limiti sonradan yükseltirsen ücretlendirilir.",
          "Aşım, bir doları geçtiğinde her hafta aboneliğinin ödeme yönteminden ücretlendirilir; daha küçük tutar bir sonraki haftayı bekler. İptal ettiğinde, henüz ücretlendirilmemiş aşım bir doları geçiyorsa hemen ücretlendirilir, ardından abonelik iptal edilir; abonelik bitene kadarki aşım son gününde ücretlendirilir. Üç ay sonra hâlâ ücretlendirilmemiş, bir doların altındaki tutar silinir.",
          "Süren bir abonelik planını ve dönemini korur. Başka bir plana geçmek için aboneliğini iptal edersin: ödediğin dönemin sonuna kadar planın kalır, sonra yeni bir plan satın alabilirsin. Bir ödeme başarısız olursa Paddle birkaç gün boyunca yeniden dener; hiç gerçekleşmezse abonelik sona erer ve hesabın ücretsiz plana geçer.",
        ],
      },
      {
        heading: "5. İadeler",
        paragraphs: ["İadeler {site}/refunds adresindeki İade Politikamıza tabidir."],
      },
      {
        heading: "6. Kabul edilebilir kullanım",
        paragraphs: [
          "Hizmeti yasaları çiğnemek, başkalarına zarar vermek, spam ya da zararlı yazılım göndermek, başka sistemlere saldırmak ya da onları yoklamak, planının sınırlarını aşmanın yollarını aramak ya da hakkın olmayan içeriği saklamak için kullanamazsın. Bunu yapan bir hesabı askıya alabiliriz; yasa ya da başkalarının güvenliği engellemedikçe sebebini sana bildiririz.",
          "Mail adreslerimizin domain'ini bütün oyunlar paylaşır. Oradan yalnızca mailini bekleyen oyunculara yaz. Maillerinin çoğu geri dönerse ya da spam olarak bildirilirse, sorun çözülene kadar kodunun gönderdiği mailleri ya da hepsini durdurur, sana haber veririz.",
        ],
      },
      {
        heading: "7. Oyunların ve oyuncularının verileri",
        paragraphs: [
          "Oyunların, kodun ve oyuncularının oluşturduğu veriler senindir. Bize yalnızca hizmeti senin için çalıştırmak için gereken hakları verirsin.",
          "Oyuncularının verileri için veri sorumlusu sensin; biz bu verileri senin adına ve yalnızca hizmeti çalıştırmak için işleriz: satmayız, reklam için kullanmayız, hizmetin çalışması ve güvenliği dışında içine bakmayız. Oyuncularına verilerinin nasıl kullanıldığını anlatmak ve bunun için hukuki bir dayanağa sahip olmak senin sorumluluğundadır.",
        ],
      },
      {
        heading: "8. Sorumluluk",
        paragraphs: [
          "Yasanın izin verdiği ölçüde dolaylı zararlardan, kâr kaybından ya da veri kaybından sorumlu değiliz; toplam sorumluluğumuz, talepten önceki on iki ayda bize ödediğin tutarla sınırlıdır. Bu şartlardaki hiçbir hüküm, yasanın sınırlanmasına izin vermediği sorumluluğu sınırlamaz.",
        ],
      },
      {
        heading: "9. Sona erme",
        paragraphs: [
          "Oyunlarını silebilir ve hesabını istediğin zaman kapatabilirsin. Bu şartları ciddi biçimde ihlal edersen sözleşmeyi sona erdirebiliriz. Kapatılan bir hesabın verileri, yasanın saklamamızı istedikleri dışında, 30 gün içinde silinir.",
        ],
      },
      {
        heading: "10. Değişiklikler ve uygulanacak hukuk",
        paragraphs: [
          "Bu şartları güncelleyebiliriz; önemli bir değişiklik yürürlüğe girmeden önce e-postayla ya da panelde bildirilir ve yukarıdaki tarih her sürümde değişir. Bu şartlar {country} hukukuna tabidir; tüketicilerin yaşadıkları yerdeki hakları saklıdır.",
        ],
      },
    ],
  },
  privacy: {
    title: "Gizlilik Politikası ve KVKK Aydınlatma Metni",
    lead: "Bu metin, 6698 sayılı Kişisel Verilerin Korunması Kanunu ve GDPR kapsamında, {site} sitesini kullandığında {name} tarafından hangi kişisel verilerinin hangi amaçla işlendiğini ve haklarını anlatır.",
    sections: [
      {
        heading: "1. Veri sorumlusu",
        paragraphs: ["Kişisel verilerinin sorumlusu {name}'dir. Adres: {address}, {country}. Verilerinle ilgili her konuda {email} adresine yazabilirsin."],
      },
      {
        heading: "2. İşlenen veriler",
        paragraphs: [
          "Hesap: e-posta adresin, görünen adın, şifrenin özeti (şifrenin kendisi asla) ya da Google ile giriş yapıyorsan Google hesabın.",
          "Hizmetin kullanımı: oyunların ve ayarları, kodun, planının kullanımı ve hizmetin çalışması ve güvenliği için gereken kayıtlar; giriş zamanları ve IP adresleri dahil.",
          "Ödemeler: ödeme bilgilerini satıcı (Merchant of Record) olarak Paddle toplar. Biz yalnızca müşteri numaranı, aboneliğini, durumunu ve faturalarını alırız; kart bilgilerin bize hiç gelmez.",
          "E-postalar: sana gönderdiğimiz kodlar, bildirimler ve cevaplar ile senin bize yazdıkların.",
          "Nereden geldiğin: {site} sitesine giden bazı bağlantılarda ?from=news gibi kısa bir ad vardır. Böyle bir bağlantıyı açtıktan sonra hesap oluşturursan bu ad hesabında kalır; böylece hangi bağlantıların işe yaradığını biliriz. Bağlantıyı açan herkes için aynı addır, yalnızca biz görürüz ve bunun için tarayıcında hiçbir şey saklanmaz.",
        ],
      },
      {
        heading: "3. İşleme amaçları ve hukuki sebepler",
        paragraphs: [
          "Kayıt olduğun hizmeti sunmak (sözleşmenin kurulması ve ifası, KVKK m. 5/2-c), hizmeti faturalamak ve yasanın istediği kayıtları tutmak (hukuki yükümlülük, m. 5/2-ç) ve hizmetin güvenliğini sağlamak, sorunları gidermek ve hangi bağlantıların buraya insan getirdiğini öğrenmek (meşru menfaat, m. 5/2-f). Verilerini satmayız ve reklam için kullanmayız.",
        ],
      },
      {
        heading: "4. Toplama yöntemi",
        paragraphs: ["Veriler, kayıt ve giriş formları, panel, API ve SDK'lar, Google ile giriş ve Paddle'ın ödeme ekranı üzerinden elektronik ortamda toplanır."],
      },
      {
        heading: "5. Aktarılan taraflar ve yurt dışına aktarım",
        paragraphs: [
          "Ödemeler, vergiler ve faturalar için Paddle'a; sunucularımızı barındıran şirketlere; gönderdiğimiz e-postalar için e-posta sağlayıcımıza; oyunların bizim adreslerimizden gönderdiği mailler için Amazon Web Services'a; yalnızca Google ile giriş yapıyorsan Google'a. Her biri yalnızca ihtiyaç duyduğunu alır ve korumakla yükümlüdür. Yetkili kurumlara yalnızca yasa gerektirdiğinde veri veririz.",
          "Bu taraflardan bazıları yurt dışındadır. Verilerin yurt dışına aktarıldığında KVKK m. 9'daki şartlara ve standart sözleşmeler gibi yasanın öngördüğü güvencelere dayanırız.",
        ],
      },
      {
        heading: "6. Oyuncularının verileri",
        paragraphs: ["Oyunlarının oyuncular hakkında tuttuğu veriler, Kullanım Şartları'nda anlatıldığı gibi senin adına işlenir. Oyuncular önce oyunun geliştiricisine başvurmalıdır."],
      },
      {
        heading: "7. Saklama süreleri",
        paragraphs: [
          "Hesap verileri hesabın açık olduğu sürece saklanır ve hesabını kapattıktan sonra 30 gün içinde silinir. Faturalar ve ödeme kayıtları vergi mevzuatının istediği süre boyunca saklanır. Güvenlik kayıtları sınırlı bir süre tutulur, sonra silinir. Eski bir e-posta adresi gibi hesabında değişen bilgiler, yalnızca hataları düzeltmek için tutulan bir kayıtta en fazla 7 gün kalır, sonra silinir. Silinenler yedeklerde en fazla dört hafta daha durur, yerlerini yenileri alınca oradan da gider. Bu yedekler verinin bulunduğu sunucunun dışında, hizmetin diğer sunucularında ve işletmecinin bir bilgisayarında şifreli durur ve onları yalnızca işletmeci açabilir.",
        ],
      },
      {
        heading: "8. Çerezler",
        paragraphs: ["Yalnızca oturumunun açık kalması ve güvenliği için gereken çerezleri kullanırız. Reklam ya da takip çerezi yoktur."],
      },
      {
        heading: "9. Hakların",
        paragraphs: [
          "KVKK m. 11 ve GDPR kapsamında; verilerinin işlenip işlenmediğini öğrenme, bilgi isteme, düzeltilmesini, silinmesini ya da bir kopyasını isteme, işlemenin kısıtlanmasını isteme ya da itiraz etme, verdiğin bir rızayı geri alma ve hukuka aykırı işleme yüzünden zarara uğradıysan zararın giderilmesini isteme hakların vardır. {email} adresine yazabilirsin; en geç 30 gün içinde cevap veririz. Kişisel Verileri Koruma Kurulu'na ya da yaşadığın yerdeki veri koruma otoritesine şikâyette bulunabilirsin.",
        ],
      },
      {
        heading: "10. Değişiklikler",
        paragraphs: ["Bu metni güncelleyebiliriz; yukarıdaki tarih her sürümde değişir ve önemli bir değişiklik e-postayla ya da panelde bildirilir."],
      },
    ],
  },
  refunds: {
    title: "İade Politikası",
    lead: "Ödediğin şeyden memnun kalmanı isteriz. {site} sitesinde iadeler şöyle işler.",
    sections: [
      {
        heading: "1. 14 gün, koşulsuz",
        paragraphs: ["Bir plandan memnun kalmazsan, o plan için ilk ödemenden itibaren 14 gün içinde iade isteyebilirsin; sebep göstermeden tutarın tamamı geri ödenir."],
      },
      {
        heading: "2. İade edilmeyenler",
        paragraphs: [
          "Bir aboneliğin ilk ödemesinden sonraki yenilemeleri ve zaten gerçekleşmiş kullanımın bedeli olan aşım, yasanın gerektirdiği durumlar dışında iade edilmez. Aboneliğini istediğin zaman iptal edebilirsin: abonelik ödediğin dönemin sonunda biter ve sonrasında ücret alınmaz.",
        ],
      },
      {
        heading: "3. Nasıl istenir",
        paragraphs: [
          "Ödemelerimizi, siparişlerimizin satıcısı (Merchant of Record) olan Paddle yönetir. İadeyi Paddle'ın sana gönderdiği makbuzdaki bağlantıdan, paddle.net adresinden ya da hesabının e-postasıyla {email} adresine yazarak isteyebilirsin. Onaylanan iade, kullandığın ödeme yöntemine genellikle birkaç gün içinde geri döner.",
        ],
      },
      {
        heading: "4. Hakların",
        paragraphs: ["Bu politika, tüketicilerin yaşadıkları yerde yasadan doğan haklarını sınırlamaz."],
      },
    ],
  },
};

const texts: Record<Language, Record<LegalDocument, Text>> = { en: english, tr: turkish };

const missing: Record<Language, string> = { en: "[set on the admin side]", tr: "[admin panelinden doldurulacak]" };

// The text of a page with who sells filled in, a missing detail shows plainly so it never goes live unnoticed
export function legalText(language: Language, document: LegalDocument, legal: Legal, site: string): Text {
  const values: Record<string, string> = {
    name: legal.name?.trim() || missing[language],
    address: legal.address?.trim() || missing[language],
    email: legal.email?.trim() || missing[language],
    country: legal.country?.trim() || missing[language],
    site,
  };
  const fill = (text: string) => text.replace(/\{(name|address|email|country|site)\}/g, (_, key: string) => values[key]);
  const text = texts[language][document];

  return { title: text.title, lead: fill(text.lead), sections: text.sections.map((section) => ({ heading: section.heading, paragraphs: section.paragraphs.map(fill) })) };
}
