<p align="center">
  <img src="docs/gorseller/kapak.png" alt="HeyKur: Kendi Switch oyun yedeklerini listeden, tek seferde yükle" width="100%">
</p>

<p align="center">
  <a href="https://github.com/heyaliriza/heykur/releases/latest"><img alt="Son sürüm" src="https://img.shields.io/github/v/release/heyaliriza/heykur?label=s%C3%BCr%C3%BCm&style=for-the-badge&color=2f6bff"></a>
  <a href="https://github.com/heyaliriza/heykur/actions/workflows/derle.yml"><img alt="Derleme" src="https://img.shields.io/github/actions/workflow/status/heyaliriza/heykur/derle.yml?label=derleme&style=for-the-badge"></a>
  <a href="LICENSE"><img alt="Lisans: GPLv3" src="https://img.shields.io/badge/lisans-GPLv3-7a3cff?style=for-the-badge"></a>
  <img alt="Platform: Switch, Atmosphère" src="https://img.shields.io/badge/Switch-Atmosph%C3%A8re-e60012?style=for-the-badge">
  <img alt="C++20" src="https://img.shields.io/badge/C%2B%2B-20-00599c?style=for-the-badge">
</p>

<p align="center">
  <a href="#-kurulum">Kurulum</a> ·
  <a href="#-ekranlar">Ekranlar</a> ·
  <a href="#-nasıl-çalışır">Nasıl çalışır</a> ·
  <a href="docs/KULLANIM.md">Kullanım kılavuzu</a> ·
  <a href="#-derleme">Derleme</a> ·
  <a href="#-english">English</a>
</p>

**HeyKur**, Atmosphère yüklü Nintendo Switch için Türkçe bir homebrew uygulaması. USB diskindeki **kendi oyun yedeklerini** tek tek seçmek yerine bir liste verirsin; HeyKur oyunları bulur, sığıp sığmadığını söyler ve hepsini doğru sırayla yükler.

> [!IMPORTANT]
> HeyKur yalnızca **sahibi olduğun oyunların yedekleri** içindir. İçinde oyun, anahtar ya da imza yaması yoktur; indirme bağlantısı vermez, internete bağlanmaz.

## ✨ Neler yapar?

| Özellik | Nasıl |
|---|---|
| 📋 **Listeden toplu yükleme** | TXT, CSV ya da JSON listendeki adları diskteki paketlerle eşleştirir. Emin olmadığını sana sorar. |
| 📦 **Bütün yaygın biçimler** | NSP, NSZ, XCI ve XCZ. Sıkıştırılmış paketler okunurken açılır, geçici dosya oluşmaz. |
| 📏 **Önce hesap** | Yüklemeden önce toplam boyutu, boş alanı ve tahmini süreyi gösterir. Sığmıyorsa başlamaz. |
| 🔁 **Durmayan kuyruk** | Hatalı oyunu atlar, sıradakine geçer. Disk çıksa ya da uygulama kapansa kaldığı yerden sürer. |
| 🇹🇷 **Türkçe yamalar** | Diskteki yama klasörünü oyuna göre bulur, SD karta kopyalar. |
| 🛡️ **SHA-256 denetimi** | Her içerik doğrulanır; bozuk paket kaydedilmez. |
| 🧹 **Yüklü oyunlar** | Konsoldaki oyunları boyutuna göre sıralar, istediklerini kaldırır. |
| 🔌 **PC bağlantısı** | USB-C ile SD kartı bilgisayarda açar; liste ve dosya atarsın. |

## 📸 Ekranlar

| Ana sayfa | Oyunlar |
|:---:|:---:|
| ![Ana sayfa](docs/gorseller/ana-sayfa.png) | ![Oyunlar ve konsoldaki durumları](docs/gorseller/oyunlar.png) |
| **Liste eşleştirme** | **Boyut özeti** |
| ![Listedeki adların eşleşmesi](docs/gorseller/eslesme.png) | ![Son liste ve boyut özeti](docs/gorseller/ozet.png) |
| **Yükleme kuyruğu** | **Sonuç** |
| ![Süren yükleme kuyruğu](docs/gorseller/kuyruk.png) | ![Yükleme sonucu](docs/gorseller/sonuc.png) |

<details>
<summary><b>Diğer ekranlar</b></summary>

| Türkçe yamalar | Yüklü oyunlar | PC bağlantısı |
|:---:|:---:|:---:|
| ![Türkçe yamalar](docs/gorseller/yamalar.png) | ![Yüklü oyunlar](docs/gorseller/yuklu-oyunlar.png) | ![PC bağlantısı](docs/gorseller/pc-baglantisi.png) |

</details>

<sub>Görüntüler bilgisayardaki önizlemeden alındı; oyun adları ve boyutlar örnektir.</sub>

## 🚀 Kurulum

**Gerekenler:** Atmosphère yüklü bir Switch, USB disk ve dock ya da OTG adaptörü.

1. [Son sürümden](https://github.com/heyaliriza/heykur/releases/latest) `toplu-yukleyici.nro` dosyasını indir.
2. SD kartta `/switch/toplu-yukleyici/` klasörüne koy.
3. Ana ekranda yüklü bir oyunu **R'yi basılı tutarak** başlat; homebrew menüsü tam modda açılır.
4. HeyKur'u aç, USB diski tak.

> [!TIP]
> Albümden açılırsa uygulama kısıtlı (applet) modda çalışır ve yükleme kapalıdır. Uygulamadaki **Ana ekrana ekle** ile doğrudan tam modda açılan bir simge kurabilirsin; bu, konsolda imza yamaları zaten varsa çalışır.

## 🎮 İlk toplu yükleme

1. Bir metin dosyasına her satıra bir oyun yaz:

   ```text
   animal crossing
   zelda breath of wild
   celeste
   ```

2. Dosyayı USB diskte `/lists/` klasörüne koy.
3. HeyKur'da **Listeden seç** → listen → eşleşmeleri kontrol et.
4. <kbd>Y</kbd> ile son listeye geç, bir kez daha <kbd>Y</kbd> ile onayla. Gerisini uygulama yapar.

Liste hazırlamak istemezsen **Oyunlar** ekranında <kbd>A</kbd> ile seçip <kbd>Y</kbd> ile yükle.

| Tuş | Ne yapar |
|:---:|---|
| <kbd>A</kbd> | Seç / çıkar |
| <kbd>B</kbd> | Geri; yüklerken iptal |
| <kbd>X</kbd> | Menü; yüklerken oyunu atla |
| <kbd>Y</kbd> | Yükle; yüklerken duraklat |
| <kbd>R</kbd> | Yalnızca eksikleri seç |
| <kbd>−</kbd> | Oyun ara |

📖 Bütün ekranlar, liste biçimleri ve kurallar: **[Kullanım kılavuzu](docs/KULLANIM.md)**

## 🧭 Nasıl çalışır?

```mermaid
flowchart LR
    A[💾 USB disk<br/>salt okunur] --> B[🔍 Tarama]
    L[📋 Liste] --> C[🧩 Eşleştirme]
    B --> C --> D[📏 Boyut özeti] --> E[🔁 Kuyruk]
    E --> F[Oyun] --> G[Güncelleme] --> H[DLC] --> I[🇹🇷 Yama]
    I -. sıradaki oyun .-> E

    classDef mavi fill:#2f6bff,stroke:#1d3fb8,color:#fff
    classDef mor fill:#7a3cff,stroke:#4c1fb0,color:#fff
    classDef yesil fill:#22c55e,stroke:#15803d,color:#04210f
    class A,B,L mavi
    class C,D,E mor
    class F,G,H,I yesil
```

- **Diskine dokunmaz.** USB disk her açılışta salt okunur bağlanır. Yazma yalnızca sen düzenleme modunu açınca ya da liste kaydetmeyi onaylayınca açılır.
- **Paketleri değiştirmez.** NCA ve ticket olduğu gibi kurulur, imza yaması uygulanmaz.
- **Yarım iş bırakmaz.** İptal, hata ya da kapanmada yarım kalan dosyalar silinir.

## 🧪 Durum

Uygulama geliştirme aşamasında. **0.9.4 gerçek konsolda henüz denenmedi**; konsol denemeleri önceki sürümlerle yapıldı:

| Özellik | Birim testi | Konsolda |
|---|:---:|:---:|
| USB tarama, NSP yükleme, Türkçe yama | ✅ | ✅ önceki sürümde |
| Yüklü işareti, arama, liste kaydetme, bildirim, oyun kaldırma (0.9.0) | ✅ | ⏳ henüz denenmedi |
| Kimliği adında yazmayan paketler, çok oyunlu kartlar, USB hatasında yeniden deneme (0.9.4) | ✅ | ⏳ henüz denenmedi |

> [!WARNING]
> Önemli kayıtlarını yedeklemeden kullanma. Sorun olursa `sdmc:/switch/toplu-yukleyici/log.txt` dosyasıyla birlikte [bildir](https://github.com/heyaliriza/heykur/issues).

## 🔨 Derleme

Docker (ya da OrbStack) ve git yeterli; devkitPro kurmak gerekmez.

```bash
./scripts/build.sh      # build/switch/toplu-yukleyici.nro
./tests/run.sh          # birim testleri (macOS), konsol gerekmez
./scripts/preview.sh    # ekranları sahte diskle sanal ekranda dener
```

Her değişiklik GitHub Actions'ta test edilip derlenir; sürümlerdeki `.nro` dosyası buradan çıkar.

<details>
<summary><b>Klasörler</b></summary>

| Klasör | İçerik |
|---|---|
| `core/` | Tarama, eşleştirme ve plan; konsoldan bağımsız |
| `install/` | Paket okuma, kurulum ve kuyruk; sahte konsolla test edilir |
| `platform/` | USB, dosya işlemleri ve konsolun kurulum servisleri |
| `mtp/` | PC bağlantısı |
| `shortcut/` | Ana ekran kısayolu |
| `ui/`, `resources/` | Ekranlar ve Türkçe metinler |
| `tests/` | Birim testleri ve ekran önizlemesi |
| `patches/` | borealis ve libusbhsfs düzeltmeleri |

</details>

## 🌍 English

**HeyKur** is a Turkish-language homebrew app for Nintendo Switch consoles running Atmosphère. It batch-installs **your own game backups** (NSP, NSZ, XCI, XCZ) from a USB drive using a simple list, shows the required space first, verifies every file with SHA-256, and resumes the queue if the drive is unplugged. It contains no games, keys or signature patches and never goes online. Copy `toplu-yukleyici.nro` to `/switch/toplu-yukleyici/` on your SD card to install it.

## Lisans

[GPLv3](LICENSE), ek atıf koşuluyla: [ATIF.md](ATIF.md). Kısayol ve yükleme kodu [sphaira](https://github.com/ITotalJustice/sphaira)'dan (GPLv3, yükleme çekirdeği `yati`) uyarlandı.

<details>
<summary><b>Kullanılan açık kaynak projeler</b></summary>

- [borealis](https://github.com/xfangfang/borealis): Apache-2.0 (yamayla)
- [libusbhsfs](https://github.com/DarkMatterCore/libusbhsfs): ISC derlemesi, içinde FatFs
- [libnx](https://github.com/switchbrew/libnx): ISC
- `shortcut/loader/`: [nx-hbloader](https://github.com/switchbrew/nx-hbloader) (ISC, [bildirim](shortcut/loader/LICENSE.md)) ve sphaira'nın değişiklikleri
- `mtp/`: akış için AOSP MtpServer (Apache-2.0) örnek alındı, kod yeniden yazıldı
- [zstd](https://github.com/facebook/zstd) 1.5.7: BSD
- [zlib](https://zlib.net): zlib lisansı
- Material Icons: Apache-2.0

</details>

Nintendo Switch, Nintendo'nun ticari markasıdır. Bu proje Nintendo ile bağlantılı değildir ve onun tarafından onaylanmamıştır.

<p align="center"><b><a href="https://heyaliriza.com/projeler/heykur">heyaliriza.com</a></b> · Türkiye'de 💙 ile yapıldı</p>
