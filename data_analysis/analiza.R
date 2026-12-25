# ==============================================================================
# MonkeysPaw - analiza očitanja nosivog monitora biomarkera
#
# Ulaz:   CSV u formatu GET /api/devices/{id}/export.csv
#         (podrazumijevano simulirani_podaci.csv pored ove skripte)
# Izlaz:  rezultati/<ime CSV-a>/ (tabele .csv i grafici .png) + ispis u konzoli
#
# Pokretanje:
#   Rscript data_analysis/analiza.R                      # simulirani podaci
#   Rscript data_analysis/analiza.R putanja/izvoz.csv    # pravi izvoz sa dashboarda
# U RStudiju: otvoriti fajl i kliknuti Source.
#
# Potreban paket: ggplot2   ->   install.packages("ggplot2")
#
# NAPOMENA: simulirani_podaci.csv NIJE mjerenje na čovjeku. Vrijednosti su
# generisane iz normalnih raspodjela sa zadatim prosjekom po scenariju, pa
# rezultati provjeravaju pravila i ovu skriptu, a ne tačnost uređaja.
# ==============================================================================

library(ggplot2)
options(width = 120)

# ---- 0. Putanje --------------------------------------------------------------

folder_skripte <- function() {
  arg <- grep("^--file=", commandArgs(FALSE), value = TRUE)
  if (length(arg)) return(dirname(normalizePath(sub("^--file=", "", arg[1]))))
  for (i in rev(seq_len(sys.nframe()))) {              # source() / RStudio Source
    f <- sys.frame(i)$ofile
    if (!is.null(f)) return(dirname(normalizePath(f)))
  }
  if (dir.exists("data_analysis")) "data_analysis" else "."
}

folder   <- folder_skripte()
args     <- commandArgs(trailingOnly = TRUE)
ulaz     <- if (length(args)) args[1] else file.path(folder, "simulirani_podaci.csv")
izlaz    <- file.path(folder, "rezultati", tools::file_path_sans_ext(basename(ulaz)))
simulirano <- basename(ulaz) == "simulirani_podaci.csv"
dir.create(izlaz, showWarnings = FALSE, recursive = TRUE)

# ---- 1. Pragovi i nazivi (isto kao monkeyspaw/appsettings.json) --------------

MIN_KVALITET <- 0.8
Z_PRAG       <- 1.0
Z_NAPOR      <- 2.0
MIN_SD       <- c(hr = 2, rmssd = 5, skin_temp_c = 0.2, motion_rms = 0.02)

SCENARIJI <- c(rest = "Mirovanje", paced_breathing = "Disanje u ritmu",
               mental_arithmetic = "Mentalna aritmetika", walking = "Hodanje",
               warm_room = "Topla prostorija", other = "Ostalo")
KLASE <- c(rest = "Mirovanje", stress = "Stres", physical_exertion = "Fizički napor",
           heat_stress = "Toplotno opterećenje", low_quality = "Nizak kvalitet",
           unclassified = "Neklasificirano")
SIGNALI <- c(hr = "Puls (bpm)", rmssd = "RMSSD (ms)", spo2 = "SpO2 (%)",
             skin_temp_c = "Temp. kože (°C)", motion_rms = "Pokret (g)")

naslov  <- function(x) cat("\n", strrep("=", 70), "\n", x, "\n", strrep("=", 70), "\n", sep = "")
sacuvaj <- function(df, ime) write.csv(df, file.path(izlaz, ime), row.names = FALSE, fileEncoding = "UTF-8")

# ---- 2. Učitavanje i provjera kvaliteta podataka -----------------------------

d <- read.csv(ulaz, na.strings = c("", "NA"), stringsAsFactors = FALSE, encoding = "UTF-8")

potrebne <- c("reading_id", "timestamp_utc", names(SIGNALI), "quality", "class",
              "z_hr", "z_rmssd", "z_skin_temp", "z_motion", "scenario", "expected_class")
if (length(nema <- setdiff(potrebne, names(d)))) stop("U CSV-u nedostaju kolone: ", toString(nema))
if (!nrow(d)) stop("CSV nema nijedno očitanje.")

d$vrijeme <- as.POSIXct(d$timestamp_utc, format = "%Y-%m-%dT%H:%M:%SZ", tz = "UTC")
d <- d[order(d$vrijeme), ]
dobar <- d$quality >= MIN_KVALITET

naslov("1. PREGLED PODATAKA")
if (simulirano) cat("SIMULIRANI PODACI (nije mjerenje na čovjeku)\n")
razmak <- as.numeric(diff(d$vrijeme), units = "mins")
cat("Fajl:              ", basename(ulaz), "\n")
cat("Očitanja:          ", nrow(d), "\n")
cat("Period (UTC):      ", format(min(d$vrijeme)), "do", format(max(d$vrijeme)), "\n")
cat("Prekidi > 1,5 min: ", sum(razmak > 1.5), "\n")
cat("Dupli timestampi:  ", sum(duplicated(d$vrijeme)), "\n")
cat("Kvalitet < 0,8:    ", sum(!dobar), sprintf("(%.1f %%)\n", 100 * mean(!dobar)))
cat("Bez pulsa:         ", sum(is.na(d$hr)), "\n")
cat("\nOčitanja po scenariju:\n")
print(table(scenario = ifelse(is.na(d$scenario), "(bez oznake)", SCENARIJI[d$scenario])))

# ---- 3. Deskriptivna statistika po scenariju ---------------------------------

# Samo označena očitanja dobrog kvaliteta, kao što radi i klasifikator.
s <- d[!is.na(d$scenario) & dobar, ]
s$scenario <- factor(s$scenario, levels = names(SCENARIJI))

naslov("2. DESKRIPTIVNA STATISTIKA (kvalitet >= 0,8)")
if (nrow(s)) {
  opis <- do.call(rbind, lapply(names(SIGNALI), function(v) {
    do.call(rbind, lapply(split(s, s$scenario, drop = TRUE), function(g) {
      x <- g[[v]][!is.na(g[[v]])]
      data.frame(signal = SIGNALI[[v]], scenario = SCENARIJI[[as.character(g$scenario[1])]],
                 n = length(x), prosjek = mean(x), sd = sd(x), medijan = median(x),
                 min = min(x), max = max(x))
    }))
  }))
  rownames(opis) <- NULL
  sacuvaj(opis, "deskriptivna_statistika.csv")

  print(data.frame(opis[1:3], lapply(opis[4:8], function(x) format(signif(x, 4), scientific = FALSE, drop0trailing = TRUE))),
        row.names = FALSE)
} else cat("Nema označenih scenarija.\n")

# ---- 4. Razlike u odnosu na mirovanje ----------------------------------------

# Kruskal-Wallis za svaki signal, zatim Wilcoxon svakog scenarija protiv
# mirovanja (Holmova korekcija preko svih poređenja). Uzastopne minute kod pravog
# mjerenja nisu nezavisne, pa su tada p-vrijednosti samo orijentacione.
naslov("3. RAZLIKE U ODNOSU NA MIROVANJE")
ostali <- setdiff(levels(droplevels(s$scenario)), "rest")
if ("rest" %in% s$scenario && length(ostali)) {
  kw <- sapply(names(SIGNALI), function(v) kruskal.test(s[[v]], droplevels(s$scenario))$p.value)
  cat("Kruskal-Wallis, p po signalu:\n")
  print(setNames(format.pval(kw, digits = 2, eps = 0.001), SIGNALI), quote = FALSE)

  testovi <- do.call(rbind, lapply(names(SIGNALI), function(v) {
    do.call(rbind, lapply(ostali, function(sc) {
      a <- s[[v]][s$scenario == sc]; b <- s[[v]][s$scenario == "rest"]
      data.frame(signal = SIGNALI[[v]], scenario = SCENARIJI[[sc]],
                 razlika_prosjeka = mean(a, na.rm = TRUE) - mean(b, na.rm = TRUE),
                 p = wilcox.test(a, b, exact = FALSE)$p.value)
    }))
  }))
  testovi$p_holm <- p.adjust(testovi$p, "holm")
  testovi$znacajno <- ifelse(testovi$p_holm < 0.05, "da", "ne")
  sacuvaj(testovi, "testovi_vs_mirovanje.csv")
  cat("\nWilcoxon protiv mirovanja:\n")
  print(transform(testovi, razlika_prosjeka = format(signif(razlika_prosjeka, 3), scientific = FALSE, drop0trailing = TRUE),
                  p = format.pval(p, digits = 2, eps = 0.001),
                  p_holm = format.pval(p_holm, digits = 2, eps = 0.001)), row.names = FALSE)
} else cat("Preskočeno: potrebni su scenarij 'rest' i bar još jedan scenarij.\n")

# ---- 5. Tačnost klasifikacije ------------------------------------------------

# Ocjenjuju se označena očitanja koja je sistem klasifikovao. Prvih 15 očitanja
# mirovanja nema klasu jer se iz njih tek uči baseline.
naslov("4. TAČNOST KLASIFIKACIJE")
o <- d[!is.na(d$expected_class) & !is.na(d$class), ]

ocijeni <- function(klasa) {
  valja <- o$class != "low_quality"
  c(sva = 100 * mean(klasa == o$expected_class),
    bez_niskog_kvaliteta = 100 * mean((klasa == o$expected_class)[valja]))
}

if (nrow(o)) {
  o$tacno <- o$class == o$expected_class
  po_scenariju <- do.call(rbind, lapply(intersect(names(SCENARIJI), o$scenario), function(sc) {
    g <- o[o$scenario == sc, ]
    data.frame(scenario = SCENARIJI[[sc]], ocekivano = KLASE[[g$expected_class[1]]], n = nrow(g),
               tacno = sum(g$tacno), nizak_kvalitet = sum(g$class == "low_quality"),
               tacno_posto = round(100 * mean(g$tacno), 1))
  }))
  sacuvaj(po_scenariju, "tacnost_po_scenariju.csv")
  print(po_scenariju, row.names = FALSE)

  ci <- binom.test(sum(o$tacno), nrow(o))$conf.int
  cat(sprintf("\nUkupno: %d/%d = %.1f %% (95%% CI %.1f-%.1f %%)\n",
              sum(o$tacno), nrow(o), 100 * mean(o$tacno), 100 * ci[1], 100 * ci[2]))
  cat(sprintf("Bez prozora niskog kvaliteta: %.1f %%\n", ocijeni(o$class)[["bez_niskog_kvaliteta"]]))

  # ---- 5b. Šta bi promijenila blaža pravila za mirovanje ---------------------
  # Pravilo 5 traži da puls, RMSSD i temperatura budu unutar +/-1. Sporo disanje
  # diže RMSSD i spušta puls, što je opuštenost, a ne odstupanje. Zato se probaju
  # jednostrani uslovi, samo nad očitanjima koja su ostala neklasifikovana.
  neklas <- o$class == "unclassified"
  ublazi <- function(uslov) ifelse(neklas & !is.na(uslov) & uslov, "rest", o$class)
  temp_ok <- abs(o$z_skin_temp) <= Z_PRAG
  varijante <- list(
    "Sadašnje pravilo 5"              = o$class,
    "RMSSD samo donja granica"        = ublazi(temp_ok & abs(o$z_hr) <= Z_PRAG & o$z_rmssd >= -Z_PRAG),
    "RMSSD donja + puls samo gornja"  = ublazi(temp_ok & o$z_hr <= Z_PRAG & o$z_rmssd >= -Z_PRAG))
  poredjenje <- data.frame(
    pravilo = names(varijante),
    tacno_posto = sapply(varijante, function(k) round(ocijeni(k)[["sva"]], 1)),
    disanje_u_ritmu_posto = sapply(varijante, function(k)
      round(100 * mean((k == o$expected_class)[o$scenario == "paced_breathing"]), 1)))
  sacuvaj(poredjenje, "varijante_pravila_mirovanja.csv")
  cat("\nVarijante pravila za mirovanje:\n")
  print(poredjenje, row.names = FALSE)
} else cat("Nema klasifikovanih očitanja sa očekivanom klasom.\n")

# ---- 6. Provjera: z-vrijednosti i klase izračunate u R-u ---------------------

# Baseline se računa iz svih očitanja mirovanja. Backend ga uči postepeno, pa su
# male razlike u ranim očitanjima očekivane.
naslov("5. PROVJERA PRAVILA U R-u")
b <- s[s$scenario == "rest", ]
if (nrow(b) >= 2) {
  metrike  <- names(MIN_SD)
  baseline <- data.frame(metrika = metrike, prosjek = sapply(b[metrike], mean, na.rm = TRUE),
                         sd = sapply(b[metrike], sd, na.rm = TRUE), min_sd = MIN_SD, n = nrow(b))
  sacuvaj(baseline, "baseline.csv")
  print(transform(baseline, prosjek = signif(prosjek, 4), sd = signif(sd, 3)), row.names = FALSE)

  z <- as.data.frame(lapply(setNames(metrike, metrike), function(m)
    round((d[[m]] - baseline[m, "prosjek"]) / max(baseline[m, "sd"], MIN_SD[[m]]), 2)))

  da <- function(x) !is.na(x) & x
  mirno <- da(z$motion_rms <= Z_PRAG)
  # Od posljednjeg ka prvom pravilu, tako da prvo pravilo ima prednost.
  klasa <- rep("unclassified", nrow(d))
  klasa[da(abs(z$hr) <= Z_PRAG & abs(z$rmssd) <= Z_PRAG & abs(z$skin_temp_c) <= Z_PRAG)] <- "rest"
  klasa[da(z$hr > Z_PRAG & z$rmssd < -Z_PRAG & abs(z$skin_temp_c) <= Z_PRAG) & mirno] <- "stress"
  klasa[da(z$hr > Z_PRAG & z$skin_temp_c > Z_PRAG) & mirno] <- "heat_stress"
  klasa[da(z$motion_rms > Z_NAPOR)] <- "physical_exertion"
  klasa[!dobar] <- "low_quality"

  ima <- !is.na(d$class)
  isto <- klasa[ima] == d$class[ima]
  cat(sprintf("\nIsta klasa kao u CSV-u: %d/%d (%.1f %%)\n", sum(isto), sum(ima), 100 * mean(isto)))
  if (any(!isto)) print(data.frame(reading_id = d$reading_id, csv = d$class, r = klasa)[ima, ][!isto, ],
                        row.names = FALSE)
} else cat("Preskočeno: nema dovoljno očitanja mirovanja.\n")

# ---- 7. Epizode za alarm (odjeljak 10.1 dokumenta) ---------------------------

naslov("6. EPIZODE ZA ALARM")
z_pokret <- if (nrow(b) >= 2) z$motion_rms else rep(NA_real_, nrow(d))
mali_pokret <- ifelse(is.na(z_pokret), d$motion_rms < 0.05, z_pokret <= Z_PRAG)
pravila <- list(
  "Nizak puls (< 40, 2x)"               = list(dobar & d$hr < 40, 2),
  "Visok puls u mirovanju (> 140, 2x)"  = list(dobar & d$hr > 140 & mali_pokret, 2),
  "Nizak SpO2 (< 90 %, 3x)"             = list(dobar & d$spo2 < 90, 3),
  "Izgubljen signal (kvalitet < 0,3, 2x)" = list(d$quality < 0.3, 2))
alarmi <- do.call(rbind, lapply(names(pravila), function(ime) {
  niz <- rle(!is.na(pravila[[ime]][[1]]) & pravila[[ime]][[1]])
  kraj <- cumsum(niz$lengths); pocetak <- kraj - niz$lengths + 1
  k <- which(niz$values & niz$lengths >= pravila[[ime]][[2]])
  if (length(k)) data.frame(alarm = ime, od = format(d$vrijeme[pocetak[k]], "%Y-%m-%d %H:%M"),
                            do = format(d$vrijeme[kraj[k]], "%Y-%m-%d %H:%M"), ocitanja = niz$lengths[k])
}))
if (is.null(alarmi)) cat("Nema epizoda.\n") else {
  sacuvaj(alarmi, "alarmi.csv")
  print(alarmi, row.names = FALSE)
}

# ---- 8. Grafici --------------------------------------------------------------

PLAVA <- "#257de0"; TINTA <- "#191919"; SIVA <- "#666666"
izvor <- if (simulirano) "Simulirani podaci, nije mjerenje na čovjeku" else paste("Izvor:", basename(ulaz))
tema <- theme_minimal(base_size = 12) +
  theme(text = element_text(colour = TINTA), axis.text = element_text(colour = SIVA),
        axis.title = element_text(colour = SIVA), plot.subtitle = element_text(colour = SIVA),
        plot.caption = element_text(colour = SIVA), plot.title = element_text(face = "bold"),
        plot.title.position = "plot", strip.text = element_text(colour = TINTA, hjust = 0, face = "bold"),
        panel.grid.minor = element_blank(), panel.grid.major.x = element_blank(),
        panel.grid.major.y = element_line(colour = "#e7e7e7", linewidth = 0.3),
        plot.background = element_rect(fill = "white", colour = NA))
snimi <- function(p, ime, w, h) ggsave(file.path(izlaz, ime), p, width = w, height = h, dpi = 150, bg = "white")

dugo <- function(x) do.call(rbind, lapply(names(SIGNALI), function(v)
  data.frame(vrijeme = x$vrijeme, scenario = as.character(x$scenario), dobar = x$quality >= MIN_KVALITET,
             signal = factor(SIGNALI[[v]], levels = SIGNALI), vrijednost = x[[v]])))

# 8a. Signali kroz vrijeme, sa označenim scenarijima
l <- dugo(d)
niz <- rle(ifelse(is.na(d$scenario), "", d$scenario))
kraj <- cumsum(niz$lengths); pocetak <- kraj - niz$lengths + 1
k <- which(niz$values != "")
trake <- data.frame(od = d$vrijeme[pocetak[k]] - 30, do = d$vrijeme[kraj[k]] + 30,
                    naziv = unname(SCENARIJI[niz$values[k]]))
natpisi <- trake
natpisi$sredina <- trake$od + (trake$do - trake$od) / 2
natpisi$signal <- factor(rep(SIGNALI[[1]], nrow(trake)), levels = SIGNALI)
raspon <- range(d$hr, na.rm = TRUE)                    # prostor za natpise u prvom panelu
vrh <- data.frame(vrijeme = d$vrijeme[1], vrijednost = raspon[2] + 0.45 * diff(raspon),
                  signal = factor(SIGNALI[[1]], levels = SIGNALI))
p1 <- ggplot(l, aes(vrijeme, vrijednost)) +
  geom_rect(data = trake, aes(xmin = od, xmax = do, ymin = -Inf, ymax = Inf),
            inherit.aes = FALSE, fill = "#efefef") +
  geom_blank(data = vrh) +
  geom_line(colour = PLAVA, linewidth = 0.6, na.rm = TRUE) +
  geom_point(data = l[!l$dobar, ], shape = 21, fill = "white", colour = PLAVA, size = 2, na.rm = TRUE) +
  geom_text(data = natpisi, aes(sredina, Inf, label = sub(" ", "\n", naziv)), inherit.aes = FALSE,
            vjust = 1.2, size = 3, lineheight = 0.9, colour = TINTA) +
  facet_wrap(~signal, ncol = 1, scales = "free_y") +
  scale_x_datetime(date_labels = if (diff(range(d$vrijeme)) > as.difftime(1, units = "days")) "%d.%m. %H:%M" else "%H:%M",
                   timezone = "UTC") +
  labs(title = "Signali kroz vrijeme", x = "Vrijeme (UTC)", y = NULL, caption = izvor,
       subtitle = "Sivo: označeni scenarij. Prazan kružić: kvalitet signala ispod 0,8.") + tema
snimi(p1, "signali_kroz_vrijeme.png", 10, 9)

# 8b. Raspodjela signala po scenariju
if (nrow(s)) {
  ls <- dugo(s)
  ls$scenario <- factor(SCENARIJI[ls$scenario], levels = rev(SCENARIJI))
  p2 <- ggplot(ls, aes(vrijednost, scenario)) +
    geom_boxplot(outlier.shape = NA, width = 0.55, colour = SIVA, fill = "#cce3fd", linewidth = 0.4, na.rm = TRUE) +
    geom_point(position = position_jitter(height = 0.15, width = 0, seed = 1),
               colour = PLAVA, alpha = 0.6, size = 1.4, na.rm = TRUE) +
    facet_wrap(~signal, scales = "free_x", ncol = 2) +
    labs(title = "Signali po scenariju", x = NULL, y = NULL, caption = izvor,
         subtitle = "Jedna tačka je jedno očitanje od 60 s, kvalitet najmanje 0,8.") +
    tema + theme(plot.margin = margin(6, 18, 6, 6), panel.spacing.x = unit(18, "pt"),
                 panel.grid.major.x = element_line(colour = "#e7e7e7", linewidth = 0.3),
                 panel.grid.major.y = element_blank())
  snimi(p2, "signali_po_scenariju.png", 10, 8)
}

# 8c. Scenarij naspram dodijeljene klase
if (nrow(o)) {
  m <- as.data.frame(prop.table(table(scenario = factor(SCENARIJI[o$scenario], levels = rev(SCENARIJI[names(SCENARIJI) %in% o$scenario])),
                                      klasa = factor(KLASE[o$class], levels = KLASE)), 1), responseName = "udio")
  p3 <- ggplot(m, aes(klasa, scenario, fill = udio)) +
    geom_tile(colour = "white", linewidth = 1) +
    geom_text(aes(label = ifelse(udio > 0, sprintf("%.0f %%", 100 * udio), "")),
              colour = ifelse(m$udio > 0.5, "white", TINTA), size = 4) +
    scale_fill_gradient(low = "#f3f8fe", high = "#1757ac", limits = c(0, 1), guide = "none") +
    scale_x_discrete(position = "top", labels = function(x) sub(" ", "\n", x), drop = FALSE) +
    labs(title = "Kako je klasifikovan svaki scenarij", x = NULL, y = NULL, caption = izvor,
         subtitle = "Postotak klasifikovanih očitanja scenarija; red se sabira na 100 %.") +
    tema + theme(panel.grid.major.y = element_blank())
  snimi(p3, "scenarij_vs_klasa.png", 10, 4.5)
}

naslov("GOTOVO")
cat("Tabele i grafici su u:", normalizePath(izlaz, winslash = "/"), "\n")
