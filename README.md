# KUB1LAY AI Music Studio (0.1.0, Faz 1)

FL Studio için C++/JUCE VST3 enstrümanı.

## Durum
Çalışan: MIDI girişi, 16 sesli stereo testere dalgası synth, filtre/atak/sönüm/ses, ekran klavyesi, ayar kaydetme.
Henüz YOK: piano roll, MIDI içe/dışa aktarma, eklenti/ses taraması, üreticiler, analiz, enstrüman tanıma,
stem ayırma, düzenleme motoru, efektler, AI asistan.

## Plan
1. Ses motoru ve VST3 (bu sürüm)
2. Arayüz, piano roll, MIDI, oturum kaydı
3. Eklenti/preset/örnek tarama ve eşleştirme
4. Melodi, davul, bas/808 üreticileri
5. Referans analizi ve enstrüman tanıma
6. Düzenleme, ayrı kanallar, efektler
7. Stem ayırma (örn. Demucs, harici model) ve AI asistan (harici API)
8. Test, belge, son ZIP

## Sınırlar
- Eklenti, FL Studio'nun kanallarını veya FLEX'i yönetemez. Aktarım MIDI/WAV dosyalarıyla olur.
- Başka VST3'leri içeride çalıştırmak için ayrıca bir hosting katmanı gerekir.
- JUCE lisansı: AGPLv3 veya ticari JUCE lisansı. Satıştan önce karar verilmeli.

## Windows'ta derleme
GitHub: dosyaları KUB1LAY-AI-Music-Studio deposuna yükleyin (.github klasörü dahil), Actions bitince
`KUB1LAY-VST3-Windows` dosyasını indirin.
Yerelde (Visual Studio C++, CMake, Git): `cmake -B build` ve `cmake --build build --config Release`

## Kurulum
`.vst3` klasörünü `C:\Program Files\Common Files\VST3` içine kopyalayın. FL Studio: Options > Manage plugins >
Find installed plugins. Sonra Channel Rack'ten ekleyin.
