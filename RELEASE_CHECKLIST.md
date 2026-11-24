# Release checklist (iondisp / IONRISE products)

Open items before shipping a product with this firmware:

- [ ] **Ship the font licence.** The display uses glyphs from Roboto (SIL Open Font License 1.1).
      Include `assets/fonts/OFL.txt` with the product (box insert, manual or documentation download)
      and mention "Roboto font © The Roboto Project Authors, SIL OFL 1.1".
- [ ] Remove the development defaults: auto-off is "never" (`src/settings.c`), set a sensible default.
- [ ] Decide on read-out protection for the production firmware.
- [ ] Test the IONRISE link on the real controllers (EBiCS Lishui and Kunteng) after their integration.
