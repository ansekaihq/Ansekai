export interface CoffeeItem {
  id: string;
  name: string;
  description: string;
  price: number;
  category: 'espresso' | 'filter' | 'cold' | 'specialty';
  origin: string;
  roastLevel: 'Light' | 'Medium' | 'Dark';
}

export interface OrderItem {
  coffeeId: string;
  quantity: number;
}

export interface CreateOrderInput {
  customerName: string;
  items: OrderItem[];
}

export interface Order {
  id: string;
  customerName: string;
  items: Array<{
    coffee: CoffeeItem;
    quantity: number;
  }>;
  totalPrice: number;
  createdAt: string;
  status: 'Pending' | 'Preparing' | 'Completed';
}
