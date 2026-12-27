# Papercraft Print ET-8550 for Linux

Papercraft Print ET-8550 is a Linux app for printing papercraft on the
Epson ET-8550: boxes, cards, tags and paper models that you print, cut
out and fold. If a box is 3 inches wide in the PDF, it is 3 inches wide
on the paper.

![A two-sided gift box kit open in Papercraft Print ET-8550](docs/images/window.png)

> Papercraft Print ET-8550 is an independent project. It is not
> affiliated with, endorsed by, or supported by Epson. Product names and
> trademarks belong to their owners, and this project uses those names
> only to identify the hardware it works with. EPSON is a registered
> trademark of Seiko Epson Corporation.

## Why use it

When you print papercraft on an ET-8550 from an ordinary Linux print
dialog, you can run into three problems:

- **The size is wrong.** With some print settings, the page is printed
  slightly too small, or about 1/8 inch out of place. The parts no longer
  fit together, or you cut through the artwork.
- **Small text and thin lines are jagged.**
- **You have to choose the paper type, size, borders, tray and ink again
  for every print.** One wrong choice can waste a sheet of good paper.

With Papercraft Print ET-8550, PDFs are printed at their original size,
with smooth text and lines. You save the settings for each paper once, as
a profile, and choose that profile the next time you use the paper.

The app also helps with two common papercraft jobs:

- **Printing on both sides.** The app tells you when to turn the paper
  over and how to put it back in the printer.
- **Printing large pieces.** If some of the artwork won't fit on the
  paper, the app warns you before you print and suggests a paper size
  that is big enough.

You can print photos too, including HEIC photos from an iPhone, with or
without a white border.

For letters and other documents where the exact size doesn't matter, your
usual print dialog is all you need.

## What you need

- An Epson ET-8550. The app is designed for this printer and has only
  been tested with it.
- Epson's Linux driver, which you download from Epson's website.
- Debian 13, or another Linux distribution with Qt 6.6 or later if you
  [build the app from source](#building-from-source).

You can use paper from 4x6 to 13x19 inches, and board up to 1.3 mm thick.

## Installing on Debian 13

1. **Install Epson's driver.** Download the `.deb` file for Epson Inkjet
   Printer Driver 2 (ESC/P-R) from
   [Epson's Linux driver page](https://support.epson.net/linux/Printer/LSB_distribution_pages/en/escpr2.php).
   In the folder you downloaded it to, run:

   ```sh
   sudo apt install ./epson-inkjet-printer-escpr2_*.deb
   ```

2. **Add the printer.** In your desktop's printer settings, add the
   ET-8550 and choose the driver named "Epson ET-8550 Series -
   epson-inkjet-printer-escpr2". Do this even if your desktop has already
   added the printer, because it may have used a different driver.

   To add the printer from a terminal instead, find its address with
   `sudo lpinfo -v`, then run this command with that address in place of
   `DEVICE-ADDRESS`:

   ```sh
   sudo lpadmin -p ET-8550 -E -v 'DEVICE-ADDRESS' \
       -m lsb/usr/epson-inkjet-printer-escpr2/Epson/Epson-ET-8550_Series-epson-inkjet-printer-escpr2.ppd.gz
   ```

3. **Install Papercraft Print ET-8550.** Download the `.deb` file from the
   [Releases](../../releases) page, then run this command with the version
   you downloaded in place of `VERSION`:

   ```sh
   sudo apt install ./papercraft-print-et8550_VERSION_amd64.deb
   ```

Open Papercraft Print ET-8550 from your desktop's menu, or right-click a
PDF or photo and choose the app under "Open with".

To upgrade, download the newer `.deb` file and repeat step 3. The app
keeps the profiles you've made or changed.

## Building from source

On Debian, install the build tools and the programs the app uses to print
and to open PDFs and HEIC photos:

```sh
sudo apt install build-essential cmake qt6-base-dev zlib1g-dev \
    cups-client poppler-utils libheif-examples
```

Then build and start the app:

```sh
cmake -S . -B build
cmake --build build
./build/papercraft-print-et8550
```

To build the Debian package instead, install `dpkg-dev` and `debhelper`
and run `dpkg-buildpackage -us -uc -b`. The `.deb` file is saved in the
parent folder.

## Contributing

Bug reports and small improvements for the ET-8550 are welcome. Every
change has to be tested on an ET-8550 before it is merged, so please don't
send pull requests for other printers. If you'd like to adapt the app to
your own printer, you're free to fork it.

## License

[MIT](LICENSE)
