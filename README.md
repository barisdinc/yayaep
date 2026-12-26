# YAYAEP

**Türkçe** | [English](README.en.md)

**Yet Another Yeniden Atölye EPROM Programmer**: ATmega1284P tabanlı, seri porttan
kullanılan paralel EPROM/EEPROM okuyucu ve yazıcı.

## Neden?

Arada bir paralel EPROM okuma/yazma işimiz çıkıyor ve evdeki eski programlayıcıları
bir türlü bulamıyoruz. Bu yüzden bir tane daha yapıyoruz.

İşlemci olarak ATmega1284P'yi özellikle seçmedik: elimizde atıl duran bir tane vardı, boşa gitmesin
diye onu kullandık.

Bu seferki asıl amacımız, ELMER SS-400/E 400 W HF güç yükseltecinin kontrol kartındaki 27C256
EPROM'u okumaktı. Okuduk; döküm, açıklamalı C çevirisi, emülatör ve seri protokol ayrı bir projede:
[ELMER_SS-400_PA](https://github.com/barisdinc/ELMER_SS-400_PA).

<img src="yayaep.jpeg" alt="YAYAEP kartı" width="500">

Yapım aşaması: ATmega1284P ve ZIF soket delikli kartta. Kâğıttaki el yazısı notlar ilk taslaktır;
geçerli bağlantılar aşağıdaki tablodadır.

Esin kaynağı: [Eric Klaus, ATmega32 EPROM Programmer](https://sites.google.com/site/ericmklaus/projects-1/atmega32epromprogrammer).
Kod sıfırdan yazıldı.

## Bağlantılar

ATmega1284P, 16 MHz kristal, 32 pin ZIF soket.

| ZIF | Sinyal | AVR | | ZIF | Sinyal | AVR |
|---|---|---|---|---|---|---|
| 1 | A19 / VPP | PD7 | | 32 | VCC | - |
| 2 | A16 | PD4 | | 31 | A18 / PGM | PD6 |
| 3 | A15 / VPP | PB7 | | 30 | A17 / VCC | PD5 |
| 4 | A12 | PB4 | | 29 | A14 (PGM, WE) | PB6 |
| 5 | A7 | PA0 | | 28 | A13 / VCC | PB5 |
| 6 | A6 | PA1 | | 27 | A8 | PB0 |
| 7 | A5 | PA2 | | 26 | A9 | PB1 |
| 8 | A4 | PA3 | | 25 | A11 / VPP | PB3 |
| 9 | A3 | PA4 | | 24 | OE / VPP | PD3 |
| 10 | A2 | PA5 | | 23 | A10 | PB2 |
| 11 | A1 | PA6 | | 22 | CE | PD2 |
| 12 | A0 | PA7 | | 21 | D7 | PC0 |
| 13 | D0 | PC7 | | 20 | D6 | PC1 |
| 14 | D1 | PC6 | | 19 | D5 | PC2 |
| 15 | D2 | PC5 | | 18 | D4 | PC3 |
| 16 | GND | - | | 17 | D3 | PC4 |

Seri port: PD0 = RXD, PD1 = TXD, 115200 8N1, 5 V TTL.

CE ve OE kart üzerinde kablo testiyle doğrulandı. Farklı bağlanan bir kartta
`firmware/config.h` içinden değiştirilebilir.

24 ve 28 pinli çipler sokette **alta dayalı** takılır: 28 pinlinin 1. bacağı ZIF 3'e,
24 pinlinin 1. bacağı ZIF 5'e gelir.

## VPP ve VCC: önce bunu okuyun

* AVR'de boş pin kalmadığından VPP ve VCC **elle** (jumper/anahtar) seçilir; yazılım
  bunları açıp kapatamaz.
* 28 pinli çiplerin VCC'si (ZIF 30) PD5'ten verilir; yalnız işlem süresince açıktır.
  AVR pini 20 mA için tanımlıdır, 40 mA mutlak sınırdır. Bu, 27C serisi CMOS çipleri
  **okumak** için düşünülmüştür. NMOS 2764/27128/27256/27512 ve yazma sırasında 28C64/28C256
  daha fazla çekebilir; gerilim düşerse 28C yazmayı reddedebilir.
* Bu çiplerde ve her türlü yazmada ZIF 30'u PD5'ten **ayırıp** 5 V'a bağlayın, sokete yakın
  100 nF koyun. İkisi birlikte bağlı kalmasın. 32 pinli çiplerde PD5 A17'dir; araya jumper
  koymak iyi olur.
* ZIF 30 sürekli 5 V'taysa çipi enerji kapalıyken takıp çıkarın. 28C'de CE (ZIF 22) ve WE'den
  (ZIF 29) 5 V'a 10 kΩ pull-up, AVR reset'teyken yanlışlıkla yazmayı önler.
* 28C serisi yalnız 5 V ile yazılır; VPP **vermeyin**.
* VPP verilen ZIF pininin AVR ile bağlantısı **kesilmiş olmalıdır** (A19, A15, A11, OE).
  Yazılım o pini giriş yapar, ama giriş yapılmış bir AVR pini de 12-25 V'a dayanmaz.
* VPP'yi yalnız program istediğinde verin, istediğinde ayırın.
* VPP gerilimi üreticiye göre değişir; mutlaka çipin veri sayfasına bakın.

| Çip | VPP pini (ZIF) | VCC (ZIF) | Tipik VPP | Darbe |
|---|---|---|---|---|
| 2716 | 25 | 28 | 25 V | 50 ms |
| 2732 | 24 (OE) | 28 | 25 V, 2732A: 21 V | 50 ms |
| 2764, 27128 | 3 | 30 | 21 V, A serisi: 12,5 V | 1 ms |
| 27256 | 3 | 30 | 12,5 V | 1 ms |
| 27512 | 24 (OE) | 30 | 12,5 V | 4 x 1 ms |
| 27C64, 27C128, 27C256 | 3 | 30 | 12,75 V | 100 µs |
| 27C512 | 24 (OE) | 30 | 12,75 V | 10 x 100 µs |
| 27C010, 27C020, 27C040 | 1 | 32 | 12,75 V | 100 µs |
| 27C080 | 24 (OE) | 32 | 12,75 V | 10 x 50 µs |
| 28C16 | yok | 28 | yok | EEPROM |
| 28C64, 28C256 | yok | 30 | yok | EEPROM |

* VPP'si OE pininde olan çiplerde VPP varken geri okuma yapılamaz. Sabit sayıda darbe
  verilir, doğrulama VPP ayrıldıktan sonra yapılır.
* Okurken ayrı VPP pinini AVR 5 V'a sürer, yazma modunda (`P`) bırakır. Bu yüzden
  programlama gerilimini `P`'den önce vermeyin, `Q`'dan önce ayırın.
* Hızlı algoritmalar yazarken VCC için genelde 6-6,5 V ister. 5 V ile yazma çoğu zaman
  çalışır ama veri sayfası garantisi yoktur.

## Derleme ve AVR'ye yükleme

    sudo apt install gcc-avr avr-libc avrdude
    cd firmware
    make            # yayaep.hex
    make probe      # yalnız okur: imza, Vtarget
    make fuses      # bir kez: 16 MHz kristal, JTAG kapalı, BOD 2,7 V
    make flash

AVRISP mkII kartı beslemez; kart ayrıca 5 V ile beslenmelidir. ISP hatları PB5-PB7
(A13-A15) ile ortaktır: yükleme sırasında soket **boş**, VPP **kapalı** olsun.
USB izin hatası alırsanız `sudo` ile çalıştırın veya udev kuralı ekleyin.

## Kullanım

    pip install pyserial
    host/yayaep.py -p /dev/ttyUSB0 list
    host/yayaep.py -p /dev/ttyUSB0 read   27C256 yedek.bin
    host/yayaep.py -p /dev/ttyUSB0 blank  27C256
    host/yayaep.py -p /dev/ttyUSB0 write  27C256 rom.hex
    host/yayaep.py -p /dev/ttyUSB0 verify 27C256 rom.hex
    host/yayaep.py -p /dev/ttyUSB0 write  27C256 rom.bin --pulse 100,25 --offset 0x4000
    host/yayaep.py -p /dev/ttyUSB0 unlock 28C256     # yazma korumasını kaldırır

`.hex` Intel HEX, diğer uzantılar düz binary kabul edilir. Yazma: boşluk kontrolü,
VPP istemi, yazma, VPP ayırma istemi, tam doğrulama.

### İlk çalıştırma: kablo testi

Soket boş, VPP kapalıyken `host/yayaep.py test 22 1` ZIF 22'yi 5 V, diğer tüm sinyal
pinlerini 0 V yapar. Multimetreyle bakın; CE/OE ters mi hemen görülür. Bitince `off`.

### Seri protokol

Terminalden de kullanılabilir. Satır sonu CR veya LF; her komut `OK` ya da `ERR ...` ile biter.

| Komut | İş |
|---|---|
| `?` `I` `L` | yardım, kimlik, çip listesi |
| `T 27C256` / `S` | çip seç / durum |
| `R [adres [uzunluk]]` | Intel HEX olarak oku (sayılar hex) |
| `B` `C` `K` | boşluk kontrolü, CRC-16/XMODEM ve toplam, sokette çip var mı |
| `P` / `Q` | yazma moduna gir / çık |
| `:...` | Intel HEX kaydı; yazma modunda çipe yazar |
| `W us adet` | darbe süresi ve sayısı |
| `U` | 28C64/28C256 yazılım korumasını kaldır |
| `X zif 0/1` / `Z` | kablo testi / tüm hatları bırak |

HEX kayıtlarını tek tek gönderin ve her birinde `OK` bekleyin (akış kontrolü budur).
VPP sırası: `P`, VPP ver, kayıtlar, VPP ayır, `Q`.

## Test

`make -C test -j8 test`: gerçek firmware'i simavr'da, sanal EPROM'lara karşı, PC aracıyla
uçtan uca çalıştırır. Darbe süresi, VPP/VCC pinine sürme ve veri yolu çakışması da
denetlenir. 27C020/040/080'de yalnız yazma denenir, tam okuma denenmez.
