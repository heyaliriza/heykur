# HeyKur kullanım kılavuzu

[← Ana sayfa](../README.md)

Bütün ekranlar, kurallar ve dosya biçimleri. Kısa anlatım ana sayfada.

- [Kurulum](#kurulum)
- [Toplu yükleme](#toplu-yükleme)
- [Oyunlar ekranı](#oyunlar-ekranı)
- ["Yeni sürümü var" uyarısı](#oyun-açılırken-yeni-sürümü-var-uyarısı)
- [Yüklü oyunlar: konsoldan kaldırma](#yüklü-oyunlar-konsoldan-kaldırma)
- [Ayarlar: bitince haber ver](#ayarlar-bitince-haber-ver)
- [Türkçe yamalar](#türkçe-yamalar)
- [PC bağlantısı ve kabloyla oyun yükleme](#pc-bağlantısı)
- [Tek paket yükleme](#tek-paket-yükleme)
- [Sıkıştırılmış paketler ve oyun kartı dökümleri](#sıkıştırılmış-paketler-ve-oyun-kartı-dökümleri)
- [Liste formatı](#liste-formatı)

## Kurulum

1. `toplu-yukleyici.nro` dosyasını SD kartta `/switch/toplu-yukleyici/` klasörüne koy.
2. Ana ekranda yüklü bir oyunu **R'yi basılı tutarak** başlat; homebrew menüsü tam
   modda açılır. Albümden açılırsa uygulama applet modunda çalışır ve uyarır.
3. USB diski tak. Dock'taki USB girişi ya da OTG adaptörü kullanılabilir.
4. İstersen uygulamada **Ana ekrana ekle**'yi seç (aşağıya bak).

Hata kaydı: `sdmc:/switch/toplu-yukleyici/log.txt` (bir önceki açılışınki `log-onceki.txt`). Uygulama kapanırsa son "paket açılıyor" ya da
"boyut ölçülüyor" satırı hangi dosyada kaldığını gösterir.
Sonraki açılışta neden ekranda yazar; o sırada işlenen paket atlanır, diğerleri yüklenir. Kuyruk bitince **Hatalıları dene**
atlananı da dener

### Ana ekran kısayolu

Uygulamayı doğrudan tam modda açan bir simge kurar. Simge imzasız bir paket olduğu
için yalnız **konsolda imza yamaları zaten varsa** çalışır. Bu uygulama yama içermez
ve kurmaz; sistem reddederse hata kodunu gösterir ve eklediklerini geri alır.
`.nro` dosyasının yeri değişirse kısayol yeniden eklenmelidir.

### Diske yazma: düzenleme modu

Disk her açılışta **salt okunur** bağlanır; tarama hep bu kipte yapılır. Ad
değiştirme, taşıma ve silme için Dosyalar ekranında düzenleme modu açılır. Bu sırada
disk ayrılıp yazılabilir olarak yeniden bağlanır. Ekrandan çıkınca yeniden salt
okunur olur.

- Silmeden önce ad, dosya sayısı ve boyut gösterilip onay istenir. Geri alınamaz.
- Var olan bir dosyanın üzerine asla yazılmaz.
- Bunun dışında USB'ye yalnız, sen onaylarsan, kaydettiğin liste dosyası yazılır.
- Taşıma yalnız aynı disk içindedir. Paketlerin uzantısı değiştirilemez.

| Tuş | Dosyalar | Oyunlar | Eşleşme |
|---|---|---|---|
| A / dokunma | Klasörü aç, dosyayı seç; seçim varken klasörü de seçer | Oyunu seç / çıkar | Aday seç |
| B | Seçimi kaldır, aramayı kapat, üst klasör, kökte ana sayfa | Aramayı kapat, taramayı durdur, ana sayfa | Aramayı kapat, liste seçimi |
| X | Menü (adlandır, taşı, sil, tümünü seç, ara) | Menü (ara, tümünü seç, liste kaydet, sırala, paketler, yeniden tara, tanınmayan) | Yeniden tara |
| Y | Düzenlemeyi aç / bitir, taşırken "Buraya taşı" | Seçilenleri yükle; seçim yoksa odaktaki oyunu | Boyut özeti |
| R | Odaktaki klasörü ya da dosyayı seç | Eksikleri seç | |
| − | Bu klasörde ve alt klasörlerinde ara | Oyun ara | Satır ara |
| + | Çıkış | Çıkış | Çıkış |

### Arama ve toplu seçim

- **Dosyalar:** − bulunduğun klasörden aşağıya doğru arar, kökte bütün diski. En çok
  1000 sonuç gösterir. Seçilenler birlikte taşınır ya da silinir; silmeden önce adlar,
  dosya sayısı ve toplam boyut gösterilir. Silinemeyen ya da taşınamayan öğe ötekileri
  durdurmaz, sonunda adıyla söylenir. Başka klasöre geçince seçim bırakılır.
- **Yüklü oyunlar, Türkçe yamalar, Liste seç, Son liste:** X menüsünde "Ara" ve toplu
  seçim var. Arama açıkken "Tümünü seç" yalnız görünenleri seçer.
- **Liste seç:** R ile birkaç liste seçilir, Y hepsini tek liste gibi açar.
- Eşleşme, yükleme kuyruğu ve Tanınmayan listesinde de − arar.
- Arama yalnız ada bakar. B aramayı kapatır.

### Tarama kuralları

- Title ID ve sürüm önce dosya adından okunur: `[0100XXXXXXXXXXXX][v65536]`.
- Adda yoksa paketin içindeki `.tik` dosyasının adından, o da yoksa paketin kendi bilgisinden (CNMT)
  bulunur. CNMT'yi konsol açar: birkaç KB'lik parça hedefin geçici alanına yazılır ve hemen silinir.
- Ad yanıltıcı olabilirse de CNMT'ye bakılır: base kimliği yazılmış ama sürümü 0'dan büyük paket ya da
  aynı oyunun birden çok base'i. Okunamazsa ada güvenilir.
- Birden çok oyun içeren kart ilk oyununun altında görünür; yüklenince içindeki bütün oyunlar kurulur.
- USB'de anlık okuma hatası olursa dosya yeniden açılıp üç kez denenir.
- `v1.0.2` gibi gösterim sürümleri sayılmaz, tahmin yapılmaz. Kimliği bulunamayan
  paket nedeniyle birlikte "Tanınmayan" listesine düşer.
- Yalnız `00`, `01`, … dosyalarından oluşan klasör tek paket sayılır.
- Sonuç `sdmc:/switch/toplu-yukleyici/cache/` altında saklanır. Yolu, boyutu ve
  tarihi değişmeyen paket yeniden açılmaz.

## Toplu yükleme

Listeden seç → liste → eşleşme → **Y** son liste → **Y** onayla ve yükle.
Liste olmadan: Oyunlar → **A** ile oyunları seç → **Y** son liste; gerisi aynıdır.
Son listede oyunlar, boyutlar ve hedef görünür; **A** çıkarır. Onaydan sonra denetim yapılır,
uyarı yoksa yükleme kendiliğinden başlar.

- Sıra: oyun A base → update → (açıksa) DLC → Türkçe yama → oyun B base → …
- Son listede ve kuyrukta tahmini toplam süre yazar. İlk yüklemede 25 MB/s varsayılır; sonra
  ölçülen hız `sdmc:/switch/toplu-yukleyici/hiz.txt` dosyasında saklanıp o kullanılır.
- Başlamadan her paketin CNMT'si okunur: gerçek tür, sürüm, boyut, istenen firmware ve
  konsolda yüklü olanlar. Dosya adındaki oyunla uyuşmayan paket yüklenmez. Sığmıyorsa
  başlamaz; **A** ile oyun çıkarılır.
- Base kurulamazsa ve konsolda da yoksa o oyunun kalanı atlanır, sıradaki oyuna geçilir.
- Yüklerken **Y** duraklatır, **X** oyunu atlar, **B** iptal eder. Süren paket silinir,
  bitenler kalır.
- Disk çıkarsa kuyruk durur; takılınca **Y** ile sürer.
- Kuyruk her paketten sonra `sdmc:/switch/toplu-yukleyici/kuyruk.json` dosyasına yazılır.
  Uygulama kapanırsa disk takıldığında devam etmeyi sorar; "Liste seç" ekranının ilk
  satırında da durur. Yarım kalan paket baştan yüklenir. Kuyruk bitince dosya silinir.
- Sonuç (yüklendi / atlandı / hata + kod) ekranda ve
  `sdmc:/switch/toplu-yukleyici/sonuc.txt` dosyasında görünür. **X** hatalıları yeniden dener.

## Oyunlar ekranı

- Her oyunun yanında konsoldaki durumu yazar: **yüklü**, **update var**, **DLC eksik**,
  **yüklü değil**. "Update var", diskteki update'in konsoldakinden yeni olduğu anlamına gelir.
- **R** (Eksikler) yalnız yüklü olmayanları ve update'i eski kalanları seçer. Base'i ne diskte ne
  konsolda olan oyunu seçmez. Yalnız DLC'si eksik olanı da seçmez; DLC'ler son listede açılır.
- **−** ya da X → Oyun ara: adın birkaç harfi yeter ("zel wil"). **B** aramayı kapatır. Arama
  açıkken R ve "Tümünü seç" yalnız görünen oyunları seçer.
- Sağ üstte kaç oyun seçtiğin ve diskteki toplam boyutları yazar (base + update + DLC).
- X → Sırala: ada göre, boyuta göre ya da önce yüklü olmayanlar.
- X → Seçimi liste olarak kaydet: adını yaz, yerini seç. Liste sonra "Listeden seç" ekranında açılır.
  - **USB diske:** `/lists/` klasörüne yazılır, diskin takıldığı her konsolda görünür. Onay ister;
    disk yalnız bu dosya yazılırken yazılabilir olur. Var olan listenin üzerine yazmaz.
  - **SD karta:** yalnız bu konsolda görünür.

## Oyun açılırken "yeni sürümü var" uyarısı

Konsol her oyun için gereken en düşük sürümü ayrıca saklar. Kurulumdan sonra bu kayıt yüklü en yeni
sürüme eşitlenir. Önceden kurulmuş oyunlar için: Yüklü oyunlar → **X** → **Sürüm uyarısını düzelt**
(seçili oyunlar, seçim yoksa hepsi). Uyarı şu iki durumda sürebilir, ikisinde de çözüm daha yeni update dosyasıdır:

- Yüklü DLC, yüklü update'ten daha yenisini istiyordur.
- Konsol internete bağlanıp daha yeni bir update olduğunu öğrenmiştir. Bu durumda oyun yine başlatılabilir.

## Yüklü oyunlar: konsoldan kaldırma

Konsoldaki oyunları kapladıkları yere göre sıralar. **A** ile seç, **Y** ile kaldır. Ad ve boyut
gösterilip onay istenir. Oyun, update'i, DLC'leri ve ana ekran simgesi silinir, geri alınamaz. Kayıt
dosyalarına ve USB diske dokunulmaz. Kaldırdıktan sonra konsol yeniden okunur: sistem "tamam" deyip
bir şey bıraktıysa kalan paketler doğrudan silinir. Yine de duran oyun "kaldırıldı" sayılmaz, adıyla
yazılır; ayrıntı `log.txt` dosyasındaki "konsoldan kaldır" satırındadır. Şu an açık olan oyun kaldırılamaz. SD karttaki Türkçe yama
dosyaları yerinde kalır.

## Ayarlar: bitince haber ver

Kuyruk bitince, bir oyunda hata olunca ya da disk çıkınca ses çalar ve kumanda titrer. "Bitince uyku
modu" açılırsa kuyruk bitince 30 saniye beklenir, vazgeçilmezse konsol uyutulur (tam mod ve firmware
10.0.0 gerekir). Ayarlar `sdmc:/switch/toplu-yukleyici/ayarlar.txt` dosyasında durur.

## Türkçe yamalar

Diskte içinde `romfs` ya da `exefs` olan klasörler yama sayılır. Hangi oyuna ait olduğu klasör
adındaki Title ID'den bulunur: `0100XXXXXXXXXXXX/romfs` ya da `Oyun TR [0100XXXXXXXXXXXX]/romfs`.

- Yalnız `romfs`, `exefs`, `cheats`, `romfs.bin` ve `exefs.nsp`, SD karttaki
  `atmosphere/contents/<Title ID>/` altına **kopyalanır**; USB'deki dosyalar yerinde kalır.
- Oyun yüklerken son listede kendiliğinden eklenir (kapatılabilir) ve oyunun **en son** işi olarak
  kurulur. Base ya da update hatalıysa yama atlanır. Tek başına: Türkçe yamalar → **Y**.
- Her dosyanın boyutu kopyadan sonra SD kartta denetlenir; içi boş yama "kopyalandı" sayılmaz.
- SD kartta zaten olan dosyanın üzerine sormadan yazılmaz.
- Yaması SD kartta zaten olan ya da diskte birden çok yaması olan oyunlar son listede
  uyarıyla gösterilir, seçim Türkçe yamalar ekranında yapılır. Title ID'si olmayan klasör kopyalanmaz.
- Klasörün kendi adında Title ID yoksa üst klasörlerin adına bakılır.
- Yama kurulduktan sonra Türkçe, oyunun kendi dil ayarından seçilir. Dil listesinde yoksa konsol dilini
  İngilizce yap (bazı yamalar İngilizce metnin yerine geçer), yamanın oyunun yüklü sürümü için yapıldığını denetle, oyunu kapatıp yeniden aç.
- `.zip`/`.rar` içindeki yamalar okunmaz, önce klasöre çıkarılmalıdır.

## PC bağlantısı

![Bilgisayardan atılan oyun yüklenirken](gorseller/pc-yukleme.png)

Uygulamanın içindedir, Windows'ta ek program gerekmez. Ana sayfa → PC bağlantısı açıkken konsolu USB-C ile
PC'ye tak; SD kart PC'de MTP cihazı olarak görünür. Listeler `switch/toplu-yukleyici/lists/`
klasörüne atılır. Ekrandan çıkınca bağlantı kapanır.

**Oyun yükleme:** PC'de SD kartın yanında ikinci bir sürücü görünür: **SD karta yükle**. İçine atılan
NSP, NSZ, XCI ve XCZ dosyaları (klasör de olabilir) kopyalanmaz, doğrudan kurulur.

- Dosyalar hangi sırayla gelirse gelsin konsola base → update → DLC sırasıyla kaydedilir. Base'i ne
  yüklü ne de gelmiş update bekletilir; ekrandan base gelmeden çıkılırsa silinir.
- DLC, arkasından update gelebileceği için son dosyadan 3 saniye sonra kaydedilir.
- SHA-256 denetimi burada da kapatılamaz; bozuk ya da yarım gelen dosyadan konsolda iz kalmaz.
- Bölünmüş paketler (00, 01, ...) bu yolla yüklenmez. Applet modunda sürücü görünmez.

SD kart sürücüsü:

- Yalnız SD kart görünür; USB diski doğrudan PC'ye tak.
- Dosya önce `.yarim` adıyla yazılır, tamamlanınca asıl adını alır.
- SD kart FAT32 ise 4 GB'tan büyük dosya atılamaz.
- macOS'ta Finder MTP'yi göstermez; OpenMTP gibi bir uygulama gerekir.

## Tek paket yükleme

Oyunlar → **X** → Bu oyunun paketleri → paket. Açılan ekran paketin içindeki CNMT'yi okur; tür ve sürüm için
dosya adı değil bu esas alınır. İlk satır hedefi değiştirir (SD kart / dahili hafıza),
**Y** yükler, **X** yeniden inceler.

- Applet modunda yükleme kapalıdır.
- Base zaten yüklüyse, update ya da DLC yüklü olandan yeni değilse atlanır.
- Firmware yetersizse ya da base bulunamadıysa önce uyarır. Sığmıyorsa başlamaz.
- Her içeriğin SHA-256'sı CNMT ile karşılaştırılır; uyuşmazsa hiçbir şey kaydedilmez.
- NCA ve ticket değiştirilmez. Paket ticket istiyorsa ve içinde yoksa hata verir.
- Hata, iptal (iki kez **B**) ya da disk çıkmasında yarım dosyalar silinir. Uygulama
  yarıda kapanırsa bir sonraki açılışta silinir; bunun için geçici alanların listesi
  `sdmc:/switch/toplu-yukleyici/yarim-kalanlar.txt` dosyasında tutulur.
- Eski update ancak yenisi kaydedildikten sonra silinir.
- Sistem reddederse hata kodu gösterilir (örneğin `2002-4633`); yama uygulanmaz.

## Sıkıştırılmış paketler ve oyun kartı dökümleri

- **NSZ / XCZ:** içerik okunurken açılır, ayrı bir geçici dosya oluşmaz. Tek parça ve
  bloklu sıkıştırma desteklenir. SHA-256, açılmış içerik üzerinden denetlenir.
- **XCI / XCZ:** yalnız "secure" bölümündeki oyun yüklenir. Kart dökümündeki içerik "oyun
  kartı" diye işaretlidir ve sistem böyle içeriği hafızadan açmayabilir. Bu işareti
  değiştirmek NCA'nın imzasını bozacağı için uygulama ona dokunmaz, yüklemeden önce
  uyarır. Aynı oyunun NSP/NSZ yedeği varsa onu kullan.

## Liste formatı

TXT, CSV ve JSON dosyaları `sdmc:/switch/toplu-yukleyici/lists/` ve USB kökündeki
`/lists/` klasöründen okunur. Dosya UTF-8 olmalı (BOM olabilir), en çok 1 MB.

**TXT:** her satıra bir oyun. `#` ile başlayan satır ve baştaki `1.` gibi sıra
numarası yok sayılır.

```
animal crossing
zelda breath of wild
0100000000010000
```

**CSV:** ayırıcı virgül, noktalı virgül ya da sekme olabilir. Başlık satırında ad
sütunu `ad`, `isim`, `oyun`, `name`, `title` ya da `game`; kimlik sütunu `titleid`,
`id` ya da `tid` olmalı. Başlık yoksa Title ID'ye benzeyen hücre kimlik, harf içeren
ilk hücre ad sayılır.

```
oyun;titleid
Celeste;
Animal Crossing;01006F8002326000
```

**JSON:** bir dizi ya da içinde dizi olan bir nesne. Öğeler metin ya da CSV ile aynı
alan adlarını taşıyan nesnelerdir.

```json
["Celeste", {"name": "Animal Crossing", "titleId": "01006F8002326000"}]
```

### Eşleştirme

- Satırda 16 haneli Title ID varsa yalnız onunla eşleşir, ada bakılmaz.
- Yoksa isimle eşleşir; büyük/küçük harf, noktalama, ™/®, Türkçe karakter, fazla
  boşluk ve Roma/Arap rakamı farkı önemsizdir. Tek harfli I, V ve X harf de
  olabileceği için kendiliğinden çevrilmez, yalnız aday olarak önerilir.
- Satırdaki `nsp` ve `v1.0` gibi ekler yok sayılır, hep en yüksek update seçilir.
- Yalnız tam ad eşleşmesi **Bulundu** sayılır. Benzerler **Emin değilim** altında
  adaylarıyla gösterilir, seçimi sen yaparsın. Listedeki sayı oyunun adında yoksa o
  oyun aday bile olmaz.
- **Bulunamadı** satırları `sdmc:/switch/toplu-yukleyici/missing.txt` dosyasına yazılır.
  Dosya her eşleştirmede yenilenir; "Emin değilim" satırları yazılmaz.

### Boyut özeti

- *Diskten okunacak* paketlerin boyutudur. *Kurulunca* NCA'ların açılmış toplamıdır;
  NSZ/XCZ için paketin içindeki bölüm tablosundan okunur.
- Update'ler hep "tahmini" yazar: içlerindeki fark parçaları kurulmayabilir, gerçek
  boyut biraz küçük olabilir. Tablosu okunamayan NSZ/XCZ için dosya boyutunun 1,6 katı
  alınır.
- A ile hedef (SD kart / dahili hafıza) ve DLC seçeneği değişir, oyun çıkarılır ya da
  geri alınır. DLC'ler başta kapalıdır.
