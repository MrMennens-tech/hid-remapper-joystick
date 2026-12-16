// TechRemap - languages. The Dutch text in the code is the key; English is looked up here.
// t('Laag {n}', { n: 2 }) -> "Laag 2" / "Layer 2". A missing entry falls back to the Dutch text.

const EN = {
    // Bluetooth
    'makerdiary nRF52840 MDK USB Dongle (Bluetooth)': 'makerdiary nRF52840 MDK USB Dongle (Bluetooth)',
    'Ontvangt Bluetooth-apparaten. Druk twee keer snel op het knopje; er verschijnt een USB-schijf. Sleep het bestand erop. Alleen voor de dongle met UF2-bootloader (geleverd sinds 2023).': 'Receives Bluetooth devices. Press the little button twice quickly; a USB drive appears. Drag the file onto it. Only for the dongle with the UF2 bootloader (shipped since 2023).',
    'Naam': 'Name', 'Bewaar': 'Save', 'bijv. Knop links': 'e.g. Left button', 'Naam voor dit apparaat': 'Name for this device',
    'Laat leeg om de eigen naam van het apparaat te gebruiken.': 'Leave empty to use the device’s own name.',
    'Naam bewaard.': 'Name saved.', 'Het apparaat krijgt weer zijn eigen naam.': 'The device gets its own name back.',
    'Bluetooth': 'Bluetooth',
    'Bluetooth-apparaten': 'Bluetooth devices',
    'Deze apparaten zijn aan het bordje gekoppeld. Classic Bluetooth en BLE maken vanzelf weer verbinding. “Koppel een nieuw apparaat” is alleen voor een apparaat dat het bordje nog niet kent.':
        'These devices are paired with the board. Classic Bluetooth and BLE reconnect by themselves. “Pair a new device” is only for a device the board does not know yet.',
    'Een lijst met apparaten zit alleen in de TechRemap-firmware voor Bluetooth. Koppelen en vergeten werkt wel.': 'The device list is only in the TechRemap firmware for Bluetooth. Pairing and forgetting do work.',
    'Lijst ophalen…': 'Fetching the list…',
    'Nog geen apparaten gekoppeld. Klik op “Koppel een nieuw apparaat” en zet je apparaat in koppelmodus.': 'No devices paired yet. Click “Pair a new device” and put your device in pairing mode.',
    'Verbonden': 'Connected', 'Bezig met verbinden…': 'Connecting…', 'Bezig met koppelen…': 'Pairing…', 'Niet verbonden': 'Not connected',
    'Apparaat zonder naam': 'Unnamed device',
    'Zeker weten?': 'Are you sure?', 'Ja, vergeet': 'Yes, forget', 'Nee': 'No', 'Vergeet': 'Forget',
    'Koppel een nieuw apparaat': 'Pair a new device',
    'Vergeet alle apparaten': 'Forget all devices', 'Alle apparaten vergeten?': 'Forget all devices?', 'Ja, vergeet alles': 'Yes, forget all',
    'Koppelen: zet je apparaat in koppelmodus en klik op “Koppel een nieuw apparaat”. Het bordje zoekt dan even naar nieuwe apparaten. De knop op het bordje doet hetzelfde: kort drukken is koppelen, drie seconden vasthouden is alles vergeten.':
        'Pairing: put your device in pairing mode and click “Pair a new device”. The board then looks for new devices for a while. The button on the board does the same: a short press pairs, holding it for three seconds forgets everything.',
    'Het bordje zoekt nu naar nieuwe apparaten. Zet je apparaat in koppelmodus.': 'The board is now looking for new devices. Put your device in pairing mode.',
    '{name} is vergeten.': '{name} has been forgotten.',
    'Alle apparaten zijn vergeten.': 'All devices have been forgotten.',
    'Radio-log laden…': 'Loading radio log…',
    'Geen radio-log. Flash de nieuwe Pico-firmware en ververs de pagina (Ctrl+F5).': 'No radio log. Flash the new Pico firmware and reload the page (Ctrl+F5).',
    'Radio, totalen sinds opstarten. De /s is de laatste seconde.': 'Radio, totals since boot. The /s figure is the last second.',
    'binnengekomen {n}/s · samengevoegd {c}/s · wachtrij vol {d}/s': 'in {n}/s · merged {c}/s · queue full {d}/s',
    'totaal {n} · afgekapt {t} · te vroeg {e} · BLE-links {b}': 'total {n} · truncated {t} · too early {e} · BLE links {b}',
    'interval {iv} · latency {lat} · laatste report {id} / {len} bytes': 'interval {iv} · latency {lat} · last report {id} / {len} bytes',
    'verbroken {n}×, laatste reden 0x{why}': 'disconnected {n}×, last reason 0x{why}',
    'authenticatie mislukt': 'authentication failed',
    'verbinding verlopen (timeout)': 'connection timed out',
    'de controller verbrak de verbinding': 'the controller dropped the link',
    'het bordje verbrak de verbinding': 'the board dropped the link',
    'geen antwoord van de controller': 'no answer from the controller',
    'verbinding kwam niet tot stand': 'the connection never came up',
    'Brandt in de laagkleur: er is een apparaat verbonden.': 'Steady in the layer colour: a device is connected.',
    'Flitst één keer per seconde: nog niets verbonden, het bordje wacht op je apparaten.': 'Flashes once a second: nothing connected yet, the board is waiting for your devices.',
    'Knippert snel wit: het bordje zoekt een nieuw apparaat om te koppelen.': 'Blinks white quickly: the board is looking for a new device to pair.',
    'Deze firmware leest geen pinnen uit.': 'This firmware does not read any pins.',
    'Naam voor {pin}': 'Name for {pin}',
    'Apparaat {n}: in je koppelingen heet dit bijvoorbeeld “Linker stick · {n}”.': 'Device {n}: in your assignments it shows as e.g. “Left stick · {n}”.',
    'Positie vasthouden': 'Hold position',
    'Voor een muis of hoofdmuis (zoals een bril): de stick blijft staan waar je hem naartoe beweegt, in plaats van terug te springen.': 'For a mouse or head mouse (like glasses): the stick stays where you move it, instead of springing back.',
    'Terug naar het midden': 'Back to the middle',
    'Druk nu op de knop die de stick terugzet…': 'Now press the button that centres the stick…',
    'Geen knop: kijk zelf terug naar het midden': 'No button: look back to the middle yourself',
    'Kies knop': 'Choose button',
    'Geen': 'None',
    '{source} zet de stick terug naar het midden.': '{source} puts the stick back in the middle.',
    'Analoog {pin}': 'Analog {pin}',
    'Analoog': 'Analog',
    'Schakelaar': 'Switch',
    'Soort invoer op {pin}': 'Kind of input on {pin}',
    'joystick X': 'joystick X',
    'joystick Y': 'joystick Y',
    'potmeter': 'potentiometer',
    'bijv. Joystick': 'e.g. Joystick',
    'Een joystick of potmeter kan op de pinnen met een keuzelijst: zet die pin op Analoog. Sluit de potmeter aan op 3V3 en GND, en de middelste poot (de loper) op de pin. Twee analoge pinnen samen vormen een joystick: de eerste is X, de tweede Y.': 'A joystick or potentiometer can go on the pins that have a drop-down: set that pin to Analog. Connect the potentiometer to 3V3 and GND, and its middle leg (the wiper) to the pin. Two analog pins together make a joystick: the first is X, the second Y.',
    'Seeed XIAO nRF52840 (Bluetooth)': 'Seeed XIAO nRF52840 (Bluetooth)',
    'Ontvangt Bluetooth-apparaten. Klik twee keer snel op de resetknop; er verschijnt een schijf (XIAO-SENSE). Sleep het bestand erop.': 'Receives Bluetooth devices. Click the reset button twice quickly; a drive appears (XIAO-SENSE). Drag the file onto it.',
    'Raspberry Pi Pico 2 W (Bluetooth)': 'Raspberry Pi Pico 2 W (Bluetooth)',
    'Ontvangt classic én BLE controllers (dual-mode). Houd BOOTSEL ingedrukt terwijl je steekt; er verschijnt een schijf RP2350. Sleep het bestand erop.':
        'Receives classic and BLE controllers (dual-mode). Hold BOOTSEL while plugging in; an RP2350 drive appears. Drag the file onto it.',
    'Raspberry Pi Pico W (Bluetooth)': 'Raspberry Pi Pico W (Bluetooth)',
    'Zelfde dual-mode Bluetooth-firmware als de Pico 2 W (classic + BLE), voor de originele Pico W (RP2040). Houd BOOTSEL ingedrukt; schijf RPI-RP2.':
        'Same dual-mode Bluetooth firmware as the Pico 2 W (classic + BLE), for the original Pico W (RP2040). Hold BOOTSEL; drive RPI-RP2.',
    'classic': 'classic',
    'BLE': 'BLE',
    // firmware download
    'Download': 'Download',
    'USB-poort zelf aansluiten: D+ op GP0, D- op GP1, 5V en GND.': 'Wire the USB port yourself: D+ to GP0, D- to GP1, 5V and GND.',
    'Voor betrouwbare herkenning: weerstand R13 verwijderen.': 'For reliable detection: remove resistor R13.',
    'USB-poort zelf aansluiten: D+ op GPIO0, D- op GPIO1, VBUS en GND.': 'Wire the USB port yourself: D+ to GPIO0, D- to GPIO1, VBUS and GND.',
    'Houd de BOOT-knop op het bordje ingedrukt en steek het in je computer.': 'Hold the BOOT button on the board and plug it into your computer.',
    'Er verschijnt een USB-schijf (RPI-RP2 of RP2350). Sleep het gedownloade bestand erop.': 'A USB drive appears (RPI-RP2 or RP2350). Drag the downloaded file onto it.',
    'Het bordje start vanzelf opnieuw. Klik daarna op “Verbind bordje”.': 'The board restarts by itself. Then click “Connect board”.',
    'Andere borden en de originele firmware vind je bij': 'Other boards and the original firmware are at',
    'Firmware downloaden of bijwerken': 'Download or update firmware',
    'Nog geen firmware op je bordje? Download hem hier.': 'No firmware on your board yet? Download it here.',
    'Een ander apparaat werkt nadat je hebt opgeslagen en het bordje opnieuw hebt ingestoken.': 'A different device takes effect after you have saved and plugged the board in again.',

    'Zet het bordje klaar voor een firmware-update': 'Prepare the board for a firmware update',
    'Het bordje start opnieuw als USB-schijf, zonder dat je de BOOT-knop hoeft in te drukken. Sleep daarna het juiste bestand hieronder erop.':
        'The board restarts as a USB drive, without pressing the BOOT button. Then drag the right file below onto it.',
    'Je hebt wijzigingen die nog niet zijn opgeslagen. Die gaan verloren.': 'You have changes that are not saved yet. They will be lost.',
    'Het bordje stopt even met werken en verschijnt als USB-schijf.': 'The board stops working for a moment and appears as a USB drive.',
    'Ja, start de firmware-update': 'Yes, start the firmware update',
    'Het bordje is nu een USB-schijf. Sleep het firmwarebestand erop.': 'The board is now a USB drive. Drag the firmware file onto it.',

    'Het bord van jfedor2 in de vorm van een USB-stick, en de versie met jacks.': 'The jfedor2 board shaped like a USB stick, and the version with jacks.',
    'Bord met twee chips. Na het flashen: Instellingen → “Flash de tweede chip”.': 'Board with two chips. After flashing: Settings → “Flash the second chip”.',
    'Bord met één jack voor analoge invoer.': 'Board with one jack for analog input.',
    'Flash de tweede chip': 'Flash the second chip',
    'Dit bord heeft twee chips. Doe dit na elke firmware-update; het duurt ongeveer tien seconden.': 'This board has two chips. Do this after every firmware update; it takes about ten seconds.',
    'De tweede chip wordt nu bijgewerkt. Wacht ongeveer tien seconden voordat je verder gaat.': 'The second chip is being updated. Wait about ten seconds before you continue.',
    'HID Remapper-bord v1, v2, v5 of v6': 'HID Remapper board v1, v2, v5 or v6',
    'HID Remapper-bord v7': 'HID Remapper board v7',
    'HID Remapper-bord v3 (USB-stick) en v4': 'HID Remapper board v3 (USB stick) and v4',
    'HID Remapper-bord v1, v2, v5 en v6': 'HID Remapper board v1, v2, v5 and v6',
    'HID Remapper-bord v8': 'HID Remapper board v8',
    'HID Remapper-bord v3 of v4': 'HID Remapper board v3 or v4',

    'Testen': 'Test',
    'Druk op je knoppen of beweeg je joystick. Links zie je wat het bordje binnenkrijgt, rechts wat de pc ervan krijgt.':
        'Press your buttons or move your joystick. On the left is what the board receives, on the right what the PC gets from it.',
    'Wis lijst': 'Clear list',
    'Nog niets binnengekregen. Druk op een knop of beweeg een joystick.': 'Nothing received yet. Press a button or move a joystick.',
    'Verbind eerst een bordje.': 'Connect a board first.',
    'ingedrukt': 'pressed',
    'los': 'released',

    'HID Remapper-bord v8, 3 analoge ingangen': 'HID Remapper board v8, 3 analog inputs',
    'Aangepaste v8 met GPIO26, 27 en 28 als analoog en een NeoPixel (standaard op GP16, te wijzigen onder Bord inrichten).':
        'Modified v8 with GPIO26, 27 and 28 as analog and a NeoPixel (GP16 by default, changeable under Board setup).',
    'Analoge ingang {n}': 'Analog input {n}',

    'Joystick op de analoge ingangen': 'Joystick on the analog inputs',
    'Linker stick as links/rechts': 'Left stick axis left/right',
    'Linker stick as omhoog/omlaag': 'Left stick axis up/down',
    'Rechter stick as links/rechts': 'Right stick axis left/right',
    'Rechter stick as omhoog/omlaag': 'Right stick axis up/down',

    'Gevoeligheid': 'Sensitivity',
    'Omkeren links/rechts': 'Invert left/right',
    'Omkeren omhoog/omlaag': 'Invert up/down',

    'Midden': 'Centre',
    'Laat de stick los en klik. Dan wordt de rustpositie het midden.': 'Let go of the stick and click. Its resting position becomes the centre.',
    'Stel midden in': 'Set centre',
    'Nog geen waarde ontvangen. Beweeg de stick even en probeer het opnieuw.': 'No value received yet. Move the stick a little and try again.',
    'Midden ingesteld. Sla op op het bordje.': 'Centre set. Save to the board.',

    'Nu:': 'Now:',
    'Midden ingesteld op {v}. Sla op op het bordje.': 'Centre set to {v}. Save to the board.',

    'Heb je een draadloze FreeTap-knop?': 'Have a wireless FreeTap button?',
    'Stel hem hier in →': 'Set it up here →',
    'FreeTap instellen': 'Set up FreeTap',

    // credits
    'TechRemap is gebouwd op': 'TechRemap is built on',
    'van Jacek Fedoryński (jfedor2). Hij schreef de firmware waar alles op draait; TechRemap voegt een eenvoudigere bediening, lampjes en jacks toe.':
        'by Jacek Fedoryński (jfedor2). He wrote the firmware everything runs on; TechRemap adds simpler controls, lights and jacks.',
    'Vrijgegeven onder de': 'Released under the',
    'MIT-licentie': 'MIT license',
    'Handleiding van HID Remapper': 'HID Remapper manual',

    // shell
    'Geen bordje verbonden': 'No board connected',
    'Demo zonder bordje': 'Demo without a board',
    'Verbind bordje': 'Connect board',
    'Opslaan op bordje': 'Save to board',
    'Opgeslagen': 'Saved',
    'Bezig…': 'Saving…',
    'Donker': 'Dark',
    'Licht': 'Light',
    'Stel je bordje in': 'Set up your board',
    'Sluit het bordje met de USB-kabel aan op deze computer en klik op “Verbind bordje”. Dit werkt in Chrome en Edge.':
        'Plug the board into this computer with the USB cable and click “Connect board”. This works in Chrome and Edge.',
    'Probeer zonder bordje': 'Try without a board',
    'Deze browser kan niet met het bordje praten. Gebruik Chrome of Edge op een computer.':
        'This browser cannot talk to the board. Use Chrome or Edge on a computer.',
    'Knoppen': 'Buttons',
    'Lampjes': 'Lights',
    'Bord inrichten': 'Board setup',
    'Instellingen': 'Settings',
    'Toon': 'Show',
    'Alle lagen': 'All layers',
    'Laag {n}': 'Layer {n}',
    'laag {n}': 'layer {n}',
    'De pc ziet:': 'The PC sees:',
    'Demo: druk op je hardware': 'Demo: press your hardware',
    'Het apparaat dat de pc ziet, met toewijzingen per laag': 'The device the PC sees, with assignments per layer',

    // remap
    'Niet toegewezen': 'Not assigned',
    'Toetsenbord': 'Keyboard',
    'Klik op een toets om te kiezen welke knop of jack hem indrukt.': 'Click a key to choose which button or jack presses it.',
    'Klik op “Wijzig” en beweeg daarna de joystick die dit moet bedienen.': 'Click “Change”, then move the joystick that should drive this.',
    'Klik op “Wijzig” en druk daarna op je knop of jack.': 'Click “Change”, then press your button or jack.',
    'Wijzig': 'Change',
    'Wis': 'Clear',
    'Niets': 'Nothing',
    'Annuleer': 'Cancel',
    'Zelfde als laag 1': 'Same as layer 1',
    'Zelfde als laag 1 ({names})': 'Same as layer 1 ({names})',
    'Niets. {source} doet hier: {what}.': 'Nothing. Here {source} does: {what}.',
    'Niets op deze laag': 'Nothing on this layer',
    'Beweeg nu de joystick…': 'Move the joystick now…',
    'Druk nu op je knop of jack…': 'Press your button or jack now…',
    'Snelheid': 'Speed',
    'Dode zone': 'Dead zone',
    ' en ': ' and ',
    'Ongedaan maken': 'Undo',
    'Nog een': 'Add another',
    '{source} bedient nu ook {control} op laag {n}.': '{source} now also drives {control} on layer {n}.',
    '{source} bedient {control} niet meer op laag {n}.': '{source} no longer drives {control} on layer {n}.',
    'Verwijder {source}': 'Remove {source}',
    'Twee mensen dezelfde knop geven? Wijs de eerste toe, klik daarna op “Nog een” en druk op de tweede.':
        'Giving two people the same button? Assign the first, then click “Add another” and press the second.',
    'Druk nu op de knop of jack die de laag moet wisselen.': 'Now press the button or jack that should switch the layer.',
    '{source} ingedrukt. Klik op wat hij moet bedienen op laag {n}.': '{source} pressed. Click what it should drive on layer {n}.',
    '{source} bedient nu {control} op laag {n}.': '{source} now drives {control} on layer {n}.',
    ' Let op: op deze laag bedient {source} ook {others}.': ' Note: on this layer {source} also drives {others}.',
    '{control} doet niets meer op laag {n}.': '{control} no longer does anything on layer {n}.',
    '{control} volgt op laag {n} weer laag 1.': '{control} follows layer 1 again on layer {n}.',
    'een andere functie': 'another function',
    'Hier hoort een joystick bij. Beweeg een joystick, of gebruik de richtingen ← → ↑ ↓ voor losse knoppen.':
        'This needs a joystick. Move a joystick, or use the directions ← → ↑ ↓ for separate buttons.',
    'Hier hoort een knop of jack bij, geen joystick.': 'This needs a button or jack, not a joystick.',
    'Er is geen ruimte meer voor nog een joystick-koppeling. Verwijder eerst een andere, of een expressie in de originele HID Remapper-tool.':
        'There is no room for another joystick link. Remove another one first, or an expression in the original HID Remapper tool.',

    // layer switching
    'Laag wisselen': 'Switching layers',
    'Welke knop of jack schakelt naar een andere laag.': 'Which button or jack switches to another layer.',
    'Nog geen laagknoppen.': 'No layer buttons yet.',
    'Ga naar laag {n}': 'Go to layer {n}',
    '⇧ Laag {n} zolang ingedrukt': '⇧ Layer {n} while held',
    'Laag {n} aan/uit': 'Layer {n} on/off',
    'Verwijder': 'Remove',
    'Let op.': 'Note.',
    'Vanuit laag {n} kun je niet terug naar laag 1. Opnieuw insteken brengt je altijd terug.':
        'From layer {n} there is no way back to layer 1. Plugging the board in again always brings you back.',
    'Op': 'On',
    'ga naar': 'go to',
    'zolang ingedrukt naar': 'while held, to',
    'Kies knop of jack': 'Pick a button or jack',
    'Vanaf laag': 'From layer',
    'Soort': 'Kind',
    'Naar laag': 'To layer',
    'Kies twee verschillende lagen.': 'Pick two different layers.',
    'Laag 1 is de basis; “zolang ingedrukt” werkt alleen naar laag 2, 3 of 4.': 'Layer 1 is the base; “while held” only works towards layer 2, 3 or 4.',
    '{source} gaat naar laag {to} (op laag {from}).': '{source} goes to layer {to} (on layer {from}).',
    '{source} activeert laag {to} zolang ingedrukt (op laag {from}).': '{source} activates layer {to} while held (on layer {from}).',
    'Laagknop verwijderd.': 'Layer button removed.',
    'laag {n} (zolang ingedrukt)': 'layer {n} (while held)',
    'ga naar laag {n}': 'go to layer {n}',

    // lights
    'Dit bordje draait de officiële HID Remapper-firmware. Daarmee kun je knoppen en lagen instellen, maar dit onderdeel zit alleen in de TechRemap-firmware.':
        'This board runs the official HID Remapper firmware. You can set up buttons and layers with it, but this part is only in the TechRemap firmware.',
    'De lamp op het bordje toont in welke laag je zit. Wijzigingen zie je meteen; ze blijven pas bewaard na “Opslaan op bordje”.':
        'The light on the board shows which layer you are on. Changes show right away; they are only kept after “Save to board”.',
    'Kleur laag {n}': 'Colour of layer {n}',
    'Helderheid': 'Brightness',

    // board
    'Jacks en pinnen': 'Jacks and pins',
    'Geef elke pin waar je een jack of schakelaar aan hebt gesoldeerd een naam. Die naam zie je daarna overal in plaats van het pinnummer. Druk op een schakelaar om te zien welke pin het is.':
        'Name every pin you soldered a jack or switch to. That name is then shown everywhere instead of the pin number. Press a switch to see which pin it is.',
    'bijv. Input Jack 1': 'e.g. Input Jack 1',
    'Een schakelaar of jack sluit je aan tussen de pin en GND; meerdere schakelaars mogen dezelfde GND delen.':
        'Wire a switch or jack between the pin and GND; several switches may share the same GND.',
    'LED-strip': 'LED strip',
    'Naam voor GPIO {n}': 'Name for GPIO {n}',
    'LED-strip of -ring': 'LED strip or ring',
    'Een WS2812-strip of -ring die de laagkleur toont. Sluit de datalijn aan op de gekozen pin.':
        'A WS2812 strip or ring that shows the layer colour. Connect its data line to the chosen pin.',
    'Pin': 'Pin',
    'Geen strip': 'No strip',
    'Een andere pin werkt pas nadat je hebt opgeslagen en het bordje opnieuw hebt ingestoken.':
        'A different pin only works after you have saved and plugged the board in again.',
    'Nog niet actief.': 'Not active yet.',
    'Aantal LEDs': 'Number of LEDs',
    'Kleurvolgorde': 'Colour order',
    'GRB (meeste strips)': 'GRB (most strips)',
    'Kloppen de kleuren niet (rood en groen verwisseld)? Kies dan de andere volgorde.': 'Colours wrong (red and green swapped)? Pick the other order.',
    '{count} LEDs op deze helderheid kunnen tot ongeveer {mA} mA trekken. Dat is meer dan een USB-poort veilig levert; verlaag de helderheid of voed de strip apart.':
        '{count} LEDs at this brightness can draw up to about {mA} mA. That is more than a USB port safely supplies; lower the brightness or power the strip separately.',
    'Deze firmware kan geen strip aansturen.': 'This firmware cannot drive a strip.',

    // settings
    'De pc ziet het bordje als': 'The PC sees the board as',
    'Werkt nadat je hebt opgeslagen en het bordje opnieuw hebt ingestoken.': 'Takes effect after you have saved and plugged the board in again.',
    'De toewijzingen die je al had zijn voor het vorige apparaat gemaakt en betekenen hier iets anders.':
        'The assignments you already had were made for the previous device and mean something else here.',
    'Begin met een lege indeling': 'Start with an empty layout',
    'Behoud ze toch': 'Keep them anyway',
    'Niet-toegewezen knoppen': 'Unassigned buttons',
    'gewoon doorgeven aan de pc': 'pass straight through to the PC',
    'Handig als je een gewone controller insteekt en maar een paar knoppen wilt veranderen.': 'Useful when you plug in a normal controller and only want to change a few buttons.',
    'Reservekopie': 'Backup',
    'Bewaar als bestand': 'Save as file',
    'Laad uit bestand': 'Load from file',
    'Voor gevorderden': 'For experts',
    'Open de originele HID Remapper-tool': 'Open the original HID Remapper tool',
    'Macro’s, expressies en quirks stel je voorlopig daar in. Wat je hier instelt blijft daar zichtbaar, en andersom.':
        'Macros, expressions and quirks are set up there for now. What you set here stays visible there, and the other way round.',
    'Firmware': 'Firmware',
    'Demo, geen bordje verbonden': 'Demo, no board connected',
    'TechRemap-firmware op {board}': 'TechRemap firmware on {board}',
    'een onbekend bord': 'an unknown board',
    'Officiële HID Remapper-firmware': 'Official HID Remapper firmware',
    'Taal': 'Language',

    // messages
    'Demo: er is geen bordje om op te slaan.': 'Demo: there is no board to save to.',
    'Opgeslagen op het bordje.': 'Saved to the board.',
    'Opslaan is niet gelukt: {why}': 'Saving failed: {why}',
    'Bestand geladen. Klik op “Opslaan op bordje” om het te bewaren.': 'File loaded. Click “Save to board” to keep it.',
    'Dit bestand kan ik niet lezen: {why}': 'This file cannot be read: {why}',
    'Het bordje is losgekoppeld.': 'The board was disconnected.',

    // inputs
    'Knop {n}': 'Button {n}',
    'Toets {k}': 'Key {k}',
    'Linker stick': 'Left stick',
    'Rechter stick': 'Right stick',
    'Derde stick': 'Third stick',
    'Schuif': 'Slider',
    'Scrollwiel': 'Scroll wheel',
    'Gaspedaal': 'Accelerator',
    'Rempedaal': 'Brake',
    'Expressie {n}': 'Expression {n}',

    // device notes
    'Goed om te weten bij de Xbox Adaptive Controller en Hori Flex': 'Good to know for the Xbox Adaptive Controller and Hori Flex',
    'Een Xbox Adaptive Controller met recente firmware leest per USB-poort twee sticks, het D-pad en 12 knoppen. Met oudere firmware is dat minder; werk de controller bij in de Xbox Accessories-app.':
        'An Xbox Adaptive Controller with recent firmware reads two sticks, the D-pad and 12 buttons per USB port. Older firmware reads less; update the controller in the Xbox Accessories app.',
    'De knopnamen hier kloppen als je het bordje in de linker USB-poort van de Xbox Adaptive Controller steekt. In de rechterpoort zijn sommige knoppen verwisseld.':
        'The button names here are right when the board is in the left USB port of the Xbox Adaptive Controller. In the right port some buttons are swapped.',
    'Analoge trekkers werken op de Xbox Adaptive Controller alleen als aan/uit-knop.': 'On the Xbox Adaptive Controller, analog triggers only work as on/off buttons.',
    'De Hori Flex accepteert via USB alleen een analoge stick, geen knoppen, en één stick per poort.': 'The Hori Flex only accepts an analog stick over USB, no buttons, and one stick per port.',
    'Goed om te weten bij PlayStation': 'Good to know for PlayStation',
    'Op een PS4 werkt dit direct. Op een PS5 werkt het rechtstreeks alleen bij vechtspellen, en dan met een apart authenticatie-apparaat. Via een adapter zoals de Brook Wingman FGC2, Beloader of Besavior werkt het in alle PS5-spellen.':
        'On a PS4 this works directly. On a PS5 it only works directly in fighting games, and then with a separate authentication device. Through an adapter such as the Brook Wingman FGC2, Beloader or Besavior it works in all PS5 games.',
    'Van de touchpad wordt alleen de klik doorgegeven, geen vingerbeweging.': 'Only the click of the touchpad is passed on, not finger movement.',

    'Samen spelen: meerdere apparaten tegelijk': 'Playing together: several devices at once',
    'Met een USB-hub tussen het bordje en je apparaten sluit je er meerdere tegelijk aan, bijvoorbeeld een controller, losse knoppen, een muis en een toetsenbord.':
        'With a USB hub between the board and your devices you can connect several at once, for example a controller, separate buttons, a mouse and a keyboard.',
    'Alles komt samen in één apparaat voor de pc of console. Zo kan iemand meespelen als copiloot: de een gebruikt de controller, de ander een paar knoppen.':
        'Everything comes together as one device for the PC or console. That lets someone join in as a co-pilot: one person uses the controller, the other a few buttons.',
    'Het bordje meldt zich altijd als één apparaat; twee aparte controllers als uitvoer kan niet.':
        'The board always presents itself as one device; two separate controllers as output is not possible.',
    'Dit staat zo in de handleiding van HID Remapper. Wij hebben het met een hub zelf nog niet getest.':
        'This is what the HID Remapper manual says. We have not tested it with a hub ourselves yet.',

    // devices and controls
    'Muis + toetsenbord': 'Mouse + keyboard',
    'Muis (absoluut) + toetsenbord': 'Mouse (absolute) + keyboard',
    'Schouder links': 'Left shoulder',
    'Schouder rechts': 'Right shoulder',
    'Midden': 'Centre',
    'Zijknoppen': 'Side buttons',
    'Scrollen': 'Scrolling',
    'Cursor bewegen': 'Moving the cursor',
    'X1-knop': 'X1 button', 'X2-knop': 'X2 button',
    'Linker bumper': 'Left bumper', 'Rechter bumper': 'Right bumper',
    'Knop Y': 'Y button', 'Knop B': 'B button', 'Knop A': 'A button', 'Knop X': 'X button',
    'Driehoek': 'Triangle', 'Rondje': 'Circle', 'Kruisje': 'Cross', 'Vierkant': 'Square',
    'View-knop': 'View button', 'Menu-knop': 'Menu button', 'Share-knop': 'Share button', 'Options-knop': 'Options button',
    'PS-knop': 'PS button', 'Touchpad-klik': 'Touchpad click', 'Min-knop': 'Minus button', 'Plus-knop': 'Plus button',
    'Home-knop': 'Home button', 'Capture-knop': 'Capture button', 'Stadia-knop': 'Stadia button', 'Assistent-knop': 'Assistant button',
    'D-pad omhoog': 'D-pad up', 'D-pad rechts': 'D-pad right', 'D-pad omlaag': 'D-pad down', 'D-pad links': 'D-pad left',
    'Linker stick naar links': 'Left stick left', 'Linker stick naar rechts': 'Left stick right',
    'Linker stick omhoog': 'Left stick up', 'Linker stick omlaag': 'Left stick down', 'Linker stick indrukken': 'Left stick click',
    'Rechter stick naar links': 'Right stick left', 'Rechter stick naar rechts': 'Right stick right',
    'Rechter stick omhoog': 'Right stick up', 'Rechter stick omlaag': 'Right stick down', 'Rechter stick indrukken': 'Right stick click',
    'Cursor met joystick': 'Cursor with joystick', 'Scrollen met joystick': 'Scrolling with joystick',
    'Linkermuisknop': 'Left mouse button', 'Middelste knop (wiel)': 'Middle button (wheel)', 'Rechtermuisknop': 'Right mouse button',
    'Zijknop vooruit': 'Side button forward', 'Zijknop terug': 'Side button back',
    'Scrollen omhoog': 'Scroll up', 'Scrollen omlaag': 'Scroll down', 'Scrollen naar links': 'Scroll left', 'Scrollen naar rechts': 'Scroll right',
    'Cursor naar links': 'Cursor left', 'Cursor naar rechts': 'Cursor right', 'Cursor omhoog': 'Cursor up', 'Cursor omlaag': 'Cursor down',
    'Spatie': 'Space', 'Shift rechts': 'Right Shift', 'Alt rechts': 'Right Alt', 'Ctrl rechts': 'Right Ctrl',
};

export let lang = 'nl';
export function setLang(l) {
    lang = l === 'en' ? 'en' : 'nl';
    document.documentElement.lang = lang;
}
export function t(text, vars) {
    let out = lang === 'en' && EN[text] !== undefined ? EN[text] : text;
    if (vars) for (const k in vars) out = out.split(`{${k}}`).join(vars[k]);
    return out;
}
// "Toets Spatie" and friends are built from a prefix and a key name.
export function tKey(name) {
    if (!name.startsWith('Toets ')) return t(name);
    return t('Toets {k}', { k: t(name.slice(6)) });
}
