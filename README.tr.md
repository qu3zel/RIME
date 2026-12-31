<div align="center">

# Rime

**Ultra hafif, yerel Windows 10/11 masaüstü hava durumu, piksel-art diorama, prosedürel ortam sesi ve odak alanı**  
Saf **C++17 · Win32 · Direct3D 11 · Direct2D · DirectWrite · DirectComposition · WASAPI**

<p>
  <img src="assets/badges/platform.svg" alt="Platform: Windows 10 / 11" />
  <img src="assets/badges/cpp.svg" alt="C++17 Yerel" />
  <img src="assets/badges/binary.svg" alt="Boyut: 1.05 MB" />
  <a href="LICENSE"><img src="assets/badges/license.svg" alt="Lisans: MIT" /></a>
  <a href="https://github.com/qu3zel/RIME/releases/latest"><img src="assets/badges/download.svg" alt="İndir v1.4.2" /></a>
  <a href="https://qu3zel.github.io/RIME/"><img src="assets/badges/demo.svg" alt="Canlı Web Demo" /></a>
</p>

<p>
  <a href="README.md">English</a> &nbsp;|&nbsp; <strong>Türkçe</strong>
</p>

<p>
  <a href="https://qu3zel.github.io/RIME/">Canlı Etkileşimli Demo</a> &nbsp;·&nbsp;
  <a href="https://github.com/qu3zel/RIME/releases/latest">İndir</a> &nbsp;·&nbsp;
  <a href="#özellikler">Özellikler</a> &nbsp;·&nbsp;
  <a href="#hazır-atmosferler-ve-rime1-kodları">Atmosferler</a> &nbsp;·&nbsp;
  <a href="#klavye-kısayolları">Kısayollar</a> &nbsp;·&nbsp;
  <a href="#mimari">Mimari</a> &nbsp;·&nbsp;
  <a href="#kaynaktan-derleme">Derleme</a> &nbsp;·&nbsp;
  <a href="#sss">SSS</a>
</p>

<br />

<img src="assets/preview.png" alt="Rime v1.4.2 — Yerel Windows Masaüstü Hava Durumu, Diorama ve Odak Alanı" width="100%" />

</div>

---

## Neden Rime?

Çoğu masaüstü ambiyans uygulaması yanında koca bir Chromium tarayıcı, yüzlerce megabaytlık ses/video dosyaları ve duraklatıldığında bile pili tüketen arka plan servisleri getirir. **Rime**, doğrudan yerel Windows API'leri üzerine sıfırdan yazıldığı için işletim sisteminin doğal bir parçası gibi çalışır.

| Ölçüt | Klasik Electron / WebView Uygulaması | **Rime (`v1.4.2`)** |
| --- | --- | --- |
| **Dosya boyutu** | 90 – 250 MB kurulum paketi | **~1.05 MB** tek taşınabilir `.exe` |
| **Üçüncü parti DLL / çalışma zamanı** | Node, Chromium, FFmpeg, Qt, .NET | **0** (yalnızca yerel Windows sistem kütüphaneleri) |
| **Diskteki ses dosyaları** | 20 – 150 MB `.mp3` / `.ogg` döngüleri | **0 bayt** (6 kanallı + 16 efektli canlı C++17 WASAPI DSP) |
| **Boşta ve duraklatıldığında yük** | Aktif tarayıcı süreci ve GC döngüleri | Duraklatıldığında / kapalıyken **%0 GPU ve 0 ses thread'i** |
| **Pencere farkındalığı** | Düz duvar kağıdı veya pasif katman | **Canlı `SetWinEventHook` sınırları, Z-sırası maskeleme ve 2px kar birikmesi** |
| **Gizlilik ve telemetri** | Analitik SDK ve bulut hesapları | **Sıfır telemetri**, sıfır bulut, atomik yerel `%LOCALAPPDATA%\Rime\rime.ini` |

> **Önce tarayıcıda dene:** [Canlı Web Demosu](https://qu3zel.github.io/RIME/) üzerinde sürüklenebilir pencere kar fiziğini, köşe kırağı silmeyi, 10 atmosferi, 8 piksel-art dioramayı ve 6 kanallı Web Audio sentezleyiciyi deneyebilir; **`Rime.exe`** ile birebir uyumlu **`RIME1:`** sahne kodları üretebilirsin.

---

## Özellikler

### 10 Prosedürel Hava Motoru ve 13 Hazır Ayar

Tüm parçacıklar, kuzey ışığı şeritleri, yağmur sıçramaları, cam damlacıkları ve şimşekler önceden ayrılmış sabit bellek havuzlarında Native-Hz (`60–360 Hz`) QPC zamanlamasıyla üretilir.

| Motor | Hazır Ayarlar | Öne Çıkan Görsel ve Fiziksel Davranış |
| --- | --- | --- |
| **Kar** | `Hafif Kar`, `Yoğun Kar`, `Tipi` | Çok katmanlı taneler, pencere üst/alt 2px kar yükseklik haritası, sürüklerken dökülen kar kütleleri, imleçle kar küreme, buz sarkıtları |
| **Yağmur** | `Hafif Yağmur`, `Fırtına` | Eğimli yağmur çizgileri, pencere ve görev çubuğunda sıçramalar, cam damlacıkları, dallanan şimşekler ve senkron gök gürültüsü |
| **Sonbahar** | `Sonbahar` | Pencere başlıklarına konan, rüzgar veya imleç geçişiyle tekrar havalanan kehribar/kızıl yapraklar |
| **Sakura** | `Sakura` | Pencere kenarlarına yerleşen ve esintiyle süzülen narin kiraz çiçeği yaprakları |
| **Gece Korları** | `Közler` | Aşağıdan yukarı organik türbülansla yükselen sıcak şömine kıvılcımları |
| **Yıldız Yağmuru** | `Yıldızlar` | Hafif parıldayan gece gökyüzünde süzülen çapraz meteor izleri |
| **Kuzey Işıkları** | `Aurora` | Rüzgar ve müzik ritmine tepki veren faz-sürekli çok katmanlı aurora perdeleri |
| **Ateş Böcekleri** | `Ateş Böceği` | Bağımsız doğal ışık döngülerine sahip süzülen yaz ateş böcekleri |
| **Karahindiba** | `Karahindiba` | Rüzgar ve imleç akımıyla süzülen hafif karahindiba tohumları |
| **Lo-Fi Bokeh** | `Lo-Fi Bokeh` | Gece çalışma oturumları için sıcak, yumuşak odak dışı ışık halkaları |

---

### Hazır Atmosferler ve `RIME1:` Kodları

**İmza Sahneler** hava fiziğini, renk paletini, görev çubuğu dioramasını ve 6 kanallı ortam sesi miksini yumuşak görsel ve ~1.2 sn akustik geçişlerle tek tıkta değiştirir.

İstediğin kurulumu 28 baytlık CRC16-CCITT doğrulamalı bir **`RIME1:`** kodu olarak kopyalayabilirsin (Discord/Markdown tırnaklarını tolere eder; monitör/kısayol ayarlarını bozmaz). Aşağıdaki kodlardan herhangi birini doğrudan `Rime.exe` içinde **Sahne → Yapıştır** (veya [Web Demosu](https://qu3zel.github.io/RIME/#share)) ile yükleyebilirsin:

| İmza Sahne | Atmosfer | Diorama | Ses Miksi | Kopyalanabilir `RIME1:` Kodu |
| --- | --- | --- | --- | --- |
| **Alp Çalışma** | Yoğun Kar (`Buz`) | Kış Kulübesi | Ateş %72 · Rüzgar %36 · Odak %28 | `RIME1:AQACA6w0A0iRQmLkaW3HCn4AuFwAgAMAYAQovw` |
| **Tokyo 02:00** | Hafif Yağmur (`Neon`) | Ramen Tezgahı | Yağmur %78 · Rüzgar %24 · Ateş %14 | `RIME1:AQEDB6xsAm2cR2K0WW3KCobHJD0UgAMAYAAR_g` |
| **Kyoto Baharı** | Sakura (`Gül`) | Sakura Tapınağı | Rüzgar %44 · Gece %38 · Ateş %8 | `RIME1:AQMEBay-ACyja2LdWW3QCnMAFHBhgAMAYADlYw` |
| **Kuzey Işığı** | Aurora (`Duvar`) | Yıldız Çadırı | Rüzgar %56 · Gece %28 · Ateş %20 | `RIME1:AQYGBqygACOMOGLWWW3CCnMAM49HgAMAYAAjIQ` |
| **Gece Kahvesi** | Lo-Fi Bokeh (`Altın`) | Kahve Penceresi | Ateş %54 · Yağmur %52 · Odak %22 | `RIME1:AQkFCKxaAByHLn-gWW3ICnmFihoAgAMAYAMzpw` |
| **Kıyı Fırtınası** | Fırtına (`Buz`) | Deniz Feneri | Yağmur %92 · Rüzgar %78 · Deniz %68 | `RIME1:AQECCawABbfP22LWWW3qCpTrAMcAgAMAYKDhGA` |

Ayrıca **Özel 1 / Özel 2** kayıt yuvaları tüm sahneyi (diyorama, renk paleti ve 6 kanallı miks dahil) saklar ve eski `rime.ini` dosyalarıyla geriye dönük uyumludur.

---

### Etkileşimli Masaüstü Fiziği, Kırağı Buzu ve Dokunma Sesleri

- **Gerçek Pencere Kenarı Birikimi (`SetWinEventHook` + `DWMWA_EXTENDED_FRAME_BOUNDS`):** Kar gerçek pencere üst ve alt kenarlarında birikir, üst üste binen pencerelerin Z-sırasına uyar, pencereyi taşıdığında veya boyutlandırdığında dökülür ve görev çubuğu açılır pencerelerinin altında kalır.
- **Etkileşimli Kırağı Silme ve Yeniden Kristalleşme:** İmleci buzlu köşelerden geçirerek camı temizle; izler ~10 saniye içinde buz damarları boyunca yeniden kristalleşir (boştayken %0 ek yük).
- **Kristal Buz Sarkıtları:** Karlı pencere altlarında büyür; tıklandığında, imleçle hızlı geçildiğinde veya pencere sallandığında buz parçalarına ayrılarak kırılır.
- **İmleç Rüzgarı ve Gizli-Güvenli Klavye Esintisi:** İmleç kar yığınlarını kürer ve parçacıkları savurur; Klavye Esintisi hiçbir tuşu kaydetmeden aktif pencereden hafif bir hava dalgası yayar.
- **Ayrı Dokunma Sesleri Menüsü (`Efekt → ♪ Efekt Sesi ▾`):** Beş etkileşimli ses kategorisini ayrı ayrı aç/kapat:
  - **Köşe kırağı fırçası** (`FrostBrush` kristal fırça sesi, varsayılan kapalı)
  - **Buz sarkıtı kırılması** (varsayılan kapalı)
  - **Tıklama dalgası** (varsayılan kapalı)
  - **Diorama tıklamaları** (varsayılan açık)
  - **Arayüz ve odak tıklamaları** (varsayılan açık)

---

### 8 Etkileşimli 96×64 Piksel-Art Görev Çubuğu Dioraması

Her diorama C++17 içinde keskin en yakın komşu ölçeklemesiyle (`2×`, `3×`, `4×`) çizilir, görev çubuğunun `Sol Alt`, `Orta` veya `Sağ Alt` kısmına (yatay kaydırma ile) yerleşir ve imleç, tıklama, müzik, yağmur ve şimşeğe tepki verir:

| Diorama | Sahne Ayrıntıları |
| --- | --- |
| **Kış Kulübesi** | Karlı çamlar, sıcak şömine ışıklı pencere, tüten baca dumanı, kardan adam |
| **Kamp Ateşi** | Çadır silüeti, katmanlı piksel alev, yükselen kıvılcımlar, dumanı tüten kupa |
| **Yağmurlu Lamba** | Sıcak sokak lambası ışığı, su birikintisi yansıması, şemsiyeli kedi ve bank |
| **Sakura Tapınağı** | Kırmızı Torii kapısı, titreyen taş fener, uyuyan kedi ve uçuşan yapraklar |
| **Yıldız Çadırı** | Gece tepesi, pirinç teleskop, kamp feneri ve parıldayan takımyıldızlar |
| **Ramen Tezgahı** | Gece tezgahı, sallanan kırmızı perdeler, asılı fener ve tüten kase buharı |
| **Kahve Penceresi** | Sıcak kafe penceresi, sarkıt lamba, pencere önü bitkisi ve sıcak kahve fincanı |
| **Deniz Feneri** | Kayalık kıyı, dönen ışık huzmesi, dalgalar ve şimşek aydınlatması |

---

### 6 Kanallı Sıfır Dosyalı WASAPI Ortam Sesi Mikseri

Doğrudan Windows WASAPI üzerinde çalışan saf C++17 stereo DSP sentezleyici — **sıfır ses dosyası**, otomatik çıkış aygıtı geçişi ve kapalıyken **0 thread / %0 CPU**:

- **6 Bağımsız Kanal:** `Yağmur` (şimşekle senkron gök gürültülü), `Ateş` (şömine uğultusu ve organik çıtırtılar), `Rüzgar` (dalgalanan rüzgar akımları), `Gece` (stereo cırcır böcekleri), `Deniz` (kıyı dalgaları ve köpük sesi) ve `Odak` (sıcak kahverengi/pembe Lo-Fi çalışma gürültüsü).
- **Akıllı Ses Kısma (Ducking):** Spotify, YouTube, Discord veya oyunlar ses çaldığında seçtiğin moda yumuşakça geçer: **`Koru`** (%100), **`Kıs`** (~%22, varsayılan) veya **`Sustur`** (%0).
- **16 Prosedürel Efekt ve Rüzgar Çanı:** Pomodoro bitiş çanı, kırağı fırçası, sarkıt kırılması, su halkası ve diorama sesleri.

---

### Odak Stüdyosu 2.0, Tam Ekran Zen Modu ve Masaüstü Bileşeni

- **Pomodoro Stüdyosu:** `25/5`, `50/10`, `15/3` ve `Özel` (`5–120 dk` odak / `1–30 dk` mola) ritimleri, `rime.ini` içinde yerel günlük odak dakikası ve art arda gün **seri** takibi.
- **Molada Sakin Atmosfer Geçişi:** İsteğe bağlı olarak molada gündüz *Sakura*, gece *Ateş Böcekleri* atmosferine geçer ve odak başlayınca kayıtlı ayarlarını bozmadan eski atmosferine döner.
- **Tam Ekran Temiz Duvar Kağıdı Zen Modu:** Gerçek Windows duvar kağıdını, canlı havayı, opsiyonel dioramayı, editoryal sayacı, **`4-4-4-4` Kutu Nefes Rehberi** halkasını ve alt kenara gelince beliren hayalet kontrol çubuğu + Windows SMTC **`⏮  ⏯  ⏭`** medya kontrollerini sunar.
- **Yalnızca Masaüstü Saat ve Medya Bileşeni (`3 Stil`):** **`Editoryal`**, **`Kompakt`** (buzlu cam hap) veya **`Minimal`** görünümle yalnızca açık pencerelerin arkasında yaşar.

---

## Hızlı Başlangıç

1. [Son Sürüm](https://github.com/qu3zel/RIME/releases/latest) sayfasından **`Rime.exe`** dosyasını indir.
2. `Rime.exe` dosyasını çalıştır — kurulum gerektirmez ve yanına hiçbir dosya oluşturmaz.
3. Windows Sistem Tepsisindeki **Rime** kar tanesi simgesine sol tıklayarak 5 sekmeli Fluent 2 panelini aç, sağ tıklayarak hızlı eylemlere ulaş.
4. Tüm ayarlar ve odak istatistikleri atomik olarak `%LOCALAPPDATA%\Rime\rime.ini` dosyasına kaydedilir.

> **Windows SmartScreen Notu:** Rime ücretsiz ve kod imzasız açık kaynak bir `.exe` olduğu için ilk çalıştırmada Windows Defender SmartScreen *"Windows kişisel bilgisayarınızı korudu"* uyarısı gösterebilir. **Ek bilgi → Yine de çalıştır** diyebilir veya aşağıda 3 komutla kendin kaynaktan derleyebilirsin.

<details>
<summary><strong><code>v1.4.2</code> Rime.exe SHA-256 doğrulama kodu</strong></summary>

```powershell
Get-FileHash .\Rime.exe -Algorithm SHA256
```

Beklenen `v1.4.2` SHA-256 özeti:
```text
F94F4B17F6C107F0A1B9CA3D91F415FD56A65673536FD20F4880B02584E1B8B0
```

</details>

---

## Klavye Kısayolları

| Bağlam | Kısayol | İşlev |
| --- | --- | --- |
| **Genel** *(isteğe bağlı)* | <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>P</kbd> | Simülasyonu duraklat / devam ettir |
| **Genel** *(isteğe bağlı)* | <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>M</kbd> | Karı erit ve yüzeyleri temizle |
| **Genel** *(isteğe bağlı)* | <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>N</kbd> | Sonraki atmosfere geç |
| **Genel** *(isteğe bağlı)* | <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>D</kbd> | Yalnızca Masaüstü modunu aç / kapat |
| **Ayar Paneli** | <kbd>←</kbd> / <kbd>→</kbd> veya <kbd>Ctrl</kbd> + <kbd>Tab</kbd> | 5 sekme arasında geçiş yap |
| **Ayar Paneli** | <kbd>Esc</kbd> | Paneli kapat |
| **Tam Ekran Zen** | <kbd>Space</kbd> | Pomodoro sayacını duraklat / devam ettir |
| **Tam Ekran Zen** | <kbd>Esc</kbd> | Tam Ekran Zen modundan çık |

---

## Mimari

```mermaid
flowchart LR
    Main["main.cpp<br/>QPC Döngüsü · Ana Denetleyici"] --> Tracker["WindowTracker<br/>SetWinEventHook · DWM"]
    Main --> Engine["WeatherEngine<br/>10 Motor · 2px Yükseklik Haritası"]
    Main --> Diorama["DesktopDiorama<br/>8 × 96×64 Piksel Sahne"]
    Main --> Zen["ZenHUD<br/>Saat · Pomodoro · Duvar Kağıdı"]
    Main --> Audio["AmbientSoundEngine<br/>6 Kanal WASAPI DSP + 16 Efekt"]
    Main --> Reactor["AudioReactor<br/>WASAPI Loopback · 1024-pt FFT"]
    Main --> Media["MediaTracker<br/>Dinamik SMTC · combase.dll"]
    Main --> LiveWx["LiveWeatherClient<br/>WinHTTP · Open-Meteo"]
    Main --> Tray["TrayUI & i18n<br/>5 Sekmeli Fluent 2 Akrilik"]
    Engine --> Overlay["Overlay<br/>DirectComposition · D3D11 · D2D"]
    Diorama --> Overlay
    Zen --> Overlay
    Main --> Config["ConfigManager & SceneCodec<br/>Atomik rime.ini · RIME1:"]
```

| Modül | Windows API | Sorumluluk |
| --- | --- | --- |
| `src/overlay.*` | D3D11 · DXGI · DComp | Tıklama geçirgen flip-model katman, Zen tam ekran geçişi, GPU kaybı ve uyku/uyanma kurtarma, Per-Monitor V2 DPI, `WDA_EXCLUDEFROMCAPTURE` |
| `src/window_tracker.*` | `SetWinEventHook` · DWM | Canlı pencere sınırları, Z-sırası örtüşme dilimleri, sistem tepsisi / Hızlı Ayarlar maskeleme, tam ekran ve uygulama kuralları |
| `src/weather_engine.*` | Direct2D 1.1 | Sabit havuzlu simülasyon, 10 hava motoru, 2px kar yükseklik haritası, kırağı silme, yumuşak geçişler ve 28 bantlı görselleştirici |
| `src/weather_effects.*` | Direct2D 1.1 | Meteorlar, aurora perdeleri, cam damlacıkları, buz sarkıtları, pencere yaprakları, tıklama dalgası, yazma esintisi ve gündüz-gece tonu |
| `src/zen_hud.cpp` | WIC · DirectWrite | İsteğe bağlı duvar kağıdı yükleyici, 3 stilli masaüstü bileşeni, Zen Pomodoro HUD, nefes rehberi ve SMTC medya çubuğu |
| `src/wallpaper_palette.*` | WIC | Sıfır tutulan bitmap RAM ile duvar kağıdından baskın vurgu rengi çıkarma |
| `src/scene_codec.*` | CRC16-CCITT | 6 imza sahne ve kanonik URL uyumlu Base64 `RIME1:` paylaşım kodu kodlayıcı/çözücü |
| `src/desktop_diorama.*` | Direct2D 1.1 | İmleç, tıklama, müzik, yağmur ve şimşeğe tepkili 8 prosedürel 96×64 piksel diorama |
| `src/ambient_sound.*` | WASAPI | 6 kanallı ortam sesi mikseri, gök gürültüsü, rüzgar çanı ve 16 dokunma efekti için saf C++17 stereo DSP |
| `src/audio_reactor.*` | WASAPI Loopback | 48 kHz biquad bas filtreleri, 1024-nokta Radix-2 FFT ve uyarlanabilir AGC |
| `src/media_tracker.*` | `combase.dll` (dinamik) | Bağımlılıksız Windows SMTC çalan şarkı okuyucu ve medya kontrolleri |
| `src/live_weather.*` | WinHTTP | UTF-8 / `\uXXXX` uluslararası şehir destekli asenkron Open-Meteo HTTPS canlı hava durumu istemcisi |
| `src/tray_ui.*` & `i18n.h` | D2D · DWrite · DWM | 5 sekmeli Koyu/Açık Fluent 2 Akrilik ayar paneli, İmza Sahneler, Odak Stüdyosu 2.0, TR/EN dil desteği |
| `src/update_checker.h` | WinHTTP · PE | İsteğe bağlı GitHub Releases denetleyici ve PE doğrulamalı tek tık güncelleyici |
| `src/config.*` | Win32 Dosya · Kayıt | Atomik `.tmp` UTF-8 `%LOCALAPPDATA%\Rime\rime.ini` kaydı, yerel odak istatistikleri ve başlangıç ayarı |
| `tests/rime_tests.cpp` | CTest | Otomatik C++17 test paketi (**278/278** geçen doğrulama) |

---

## Kaynaktan Derleme

Gereksinimler: **Windows 10/11**, **CMake 3.16+** ve **MSVC (Visual Studio 2022)** veya **MinGW-w64 (UCRT + Ninja)**.

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

- Uygulama çıktısı: `build/Rime.exe`
- Test çıktısı: `build/RimeTests.exe`

---

## Yapılandırma, Gizlilik ve Kaldırma

- **Ayar konumu:** `%LOCALAPPDATA%\Rime\rime.ini` (çökme veya elektrik kesintisinde bozulmaması için geçici `.tmp` dosyası üzerinden atomik yazılır).
- **Ağ kullanımı:** Varsayılan olarak sıfır ağ bağlantısı kurar. Yalnızca **Canlı Hava Durumu** açılırsa (Open-Meteo HTTPS) veya **Güncellemeleri Denetle** tıklanırsa (GitHub Releases HTTPS) internete çıkar.
- **Temiz kaldırma:** Sistem tepsisinden kapat, açıksa *Windows ile başlat* seçeneğini kapat ve `Rime.exe` dosyasını (isteğe bağlı `%LOCALAPPDATA%\Rime` klasörüyle birlikte) sil. Geride hiçbir servis veya kalıntı bırakmaz.

---

## SSS

<details>
<summary><strong>Oyunlarda FPS düşürür mü veya tam ekran videolarda görünür mü?</strong></summary>

Hayır. **Tam Ekran Oto-Duraklatma** varsayılan olarak açıktır; tam ekran oyun veya video algılandığında Rime çizimi durdurur (`%0 GPU`) ve masaüstüne dönünce devam eder. Ayrıca **Uygulama Kuralları** ile belirli programlar için otomatik `Duraklat` veya `Hafiflet` kuralı tanımlayabilirsin.

</details>

<details>
<summary><strong>v1.4.1 sürümünden v1.4.2'ye nasıl geçilir?</strong></summary>

`v1.4.1` sürümündeki uygulama içi güncelleyicideki `cmd.exe /c` (`%%i`) hatası `v1.4.2`'de düzeltildi. Bu geçiş için [v1.4.2 Sürüm](https://github.com/qu3zel/RIME/releases/tag/v1.4.2) sayfasından `Rime.exe` dosyasını bir kez doğrudan indirmen yeterli; `v1.4.2` sonrası tüm güncellemeler uygulama içinden tek tıkla çalışır.

</details>

<details>
<summary><strong>Discord / OBS / Teams ekran paylaşımında gizleyebilir miyim?</strong></summary>

Evet. **Sistem** sekmesinden **Ekran Paylaşımında Gizle** seçeneğini açtığında Rime `WDA_EXCLUDEFROMCAPTURE` uygular; atmosfer yalnızca kendi monitöründe görünür, kayıtlar ve toplantılar tamamen temiz kalır.

</details>

<details>
<summary><strong>Farklı DPI ölçekli çoklu monitörleri destekliyor mu?</strong></summary>

Evet. Rime `Per-Monitor V2 DPI` uyumludur, negatif ikincil monitör koordinatlarını destekler ve istersen tüm monitörlerde istersen tek bir monitörde çalışabilir.

</details>

---

## Lisans

**MIT Lisansı** ile yayınlanmıştır — ayrıntılar için [LICENSE](LICENSE) dosyasına bakın.
