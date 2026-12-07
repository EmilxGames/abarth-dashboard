#pragma once
/**
 * @file safe_file.h
 * @brief Salvataggi su microSD resistenti a un taglio di corrente.
 *
 * writeFileAtomic scrive in "<path>.tmp", lo chiude con fsync e poi lo
 * rinomina al posto del file vero: se la corrente manca durante la scrittura
 * il file precedente resta intatto. FatFs non rinomina sopra un file
 * esistente, quindi tra la cancellazione del vecchio e la rinomina c'e' un
 * istante in cui esiste solo il .tmp (gia' completo): readFileExact lo
 * recupera.
 */
#include <cstddef>

namespace abarth::storage {

/// true se tutti i len byte sono stati scritti e il file e' al suo posto
bool writeFileAtomic(const char* path, const void* data, size_t len);

/// Legge esattamente len byte (false se il file manca o e' piu' corto);
/// recupera un "<path>.tmp" rimasto da un salvataggio interrotto
bool readFileExact(const char* path, void* buf, size_t len);

}  // namespace abarth::storage
