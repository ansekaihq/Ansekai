import { CoffeeItem, Order } from './types.js';

export const COFFEE_MENU: CoffeeItem[] = [
  {
    id: '1',
    name: 'Espresso',
    description: 'Zengin aromalı, yoğun gövdeli geleneksel İtalyan espressosu.',
    price: 60,
    category: 'espresso',
    origin: 'Etiyopya & Brezilya Harmanı',
    roastLevel: 'Medium'
  },
  {
    id: '2',
    name: 'Americano',
    description: 'Sıcak su ile yumuşatılmış çift shot espresso.',
    price: 75,
    category: 'espresso',
    origin: 'Kolombiya',
    roastLevel: 'Medium'
  },
  {
    id: '3',
    name: 'V60 Filtre Kahve',
    description: 'Tek kökenli nitelikli çekirdeklerden el demlemesi filtre kahve.',
    price: 90,
    category: 'filter',
    origin: 'Etiyopya Yirgacheffe',
    roastLevel: 'Light'
  },
  {
    id: '4',
    name: 'Cold Brew',
    description: '20 saat boyunca soğuk su ile demlenmiş pürüzsüz soğuk kahve.',
    price: 95,
    category: 'cold',
    origin: 'Guatemala',
    roastLevel: 'Medium'
  },
  {
    id: '5',
    name: 'Flat White',
    description: 'Kadifemsi süt köpüğü ile mikro kadife dokulu espresso.',
    price: 85,
    category: 'espresso',
    origin: 'Kosta Rika',
    roastLevel: 'Medium'
  },
  {
    id: '6',
    name: 'Spanish Latte',
    description: 'Tatlandırılmış süt ve çifte shot espresso harmanı.',
    price: 100,
    category: 'specialty',
    origin: 'Brezilya',
    roastLevel: 'Dark'
  }
];

export const ORDERS_DB: Order[] = [];
